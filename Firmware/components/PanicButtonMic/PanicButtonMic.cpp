////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonMic.cpp
//
// See PanicButtonMic.h, and its privacy note: nothing here may log, store, publish
// or return samples.
//
////////////////////////////////////////////////////////////////////////////////

#include "PanicButtonMic.h"
#include <algorithm>
#include <math.h>
#include <string.h>
#include "RaftUtils.h"
#include "RaftJson.h"
#include "DeviceManager.h"
#include "DeviceTypeRecordDynamic.h"
#include "esp_timer.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "driver/gpio.h"

using panicbuttonmic::LevelMeter;

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Constructor
PanicButtonMic::PanicButtonMic(const char* pDeviceClassName, const char* pConfigStr)
    : RaftDevice(pDeviceClassName, pConfigStr)
{
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Destructor: stop the capture task (it releases I2S0 and wipes its buffers)
PanicButtonMic::~PanicButtonMic()
{
    if (_taskHandle)
    {
        _taskStop = true;
        xTaskNotifyGive(_taskHandle);
        for (int i = 0; (i < 100) && !_taskExited; i++)
            vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (_inferTaskHandle)
    {
        _inferTaskStop = true;
        _pWakeInfer = nullptr;
        xTaskNotifyGive(_inferTaskHandle);
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    delete _pWake;
    _pWake = nullptr;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Setup: config, saved settings, the level meter and the capture task
///        Config keys (SysTypes DevMan.Devices entry; defaults are the PanicButton v0.1's):
///        clkPin (13), dataPin (12), i2sPort (0), sampleRate (16000), rightSlot (0: the mic is the left
///        channel), clkInvert (0), dsr16 (1: PDM clock 128 x the sample rate = 2.048 MHz, in the mic's
///        normal-mode range of 2.0-3.7 MHz; 0: 64 x), taskCore (0), taskPriority (5), taskStack (6144),
///        dmaDescs (6), dmaFrames (256), readSamples (256), sensDbfs (-37), pcmGainDb (0), synth ("synth"),
///        spkIdleMs (200), and the defaults of the settings: rate (250), micOn (1: the enable action's default;
///        "enable" is DevMan's). The default K (calOffset) is 94 - sensDbfs - pcmGainDb.
void PanicButtonMic::setup()
{
    RaftDevice::setup();

    // Hardware
    _clkPin = deviceConfig.getInt("clkPin", _clkPin);
    _dataPin = deviceConfig.getInt("dataPin", _dataPin);
    _i2sPort = deviceConfig.getInt("i2sPort", _i2sPort);
    _sampleRate = std::clamp<uint32_t>((uint32_t)deviceConfig.getLong("sampleRate", _sampleRate), 8000, 48000);
    _rightSlot = deviceConfig.getBool("rightSlot", _rightSlot);
    _clkInvert = deviceConfig.getBool("clkInvert", _clkInvert);
    _dsr16 = deviceConfig.getBool("dsr16", _dsr16);

    // Task: on core 0 with the synth's render task (priority 18) and the analog scan (3, 22 with an emitter
    // on). Below the synth so audio output is never starved: reads are buffered by dmaDescs x dmaFrames
    // samples (96 ms by default), so the mic can wait for the synth's render and the radio tasks
    _taskCore = std::clamp(deviceConfig.getInt("taskCore", _taskCore), 0, 1);
    _taskPriority = std::clamp(deviceConfig.getInt("taskPriority", _taskPriority), 1, (int)configMAX_PRIORITIES - 2);
    _taskStack = std::clamp<uint32_t>((uint32_t)deviceConfig.getLong("taskStack", _taskStack), 3072, 16384);
    _dmaDescs = std::clamp<uint32_t>((uint32_t)deviceConfig.getLong("dmaDescs", _dmaDescs), 2, 16);
    _dmaFrames = std::clamp<uint32_t>((uint32_t)deviceConfig.getLong("dmaFrames", _dmaFrames), 64, 1023);
    _readSamples = std::clamp<uint32_t>((uint32_t)deviceConfig.getLong("readSamples", _readSamples), 64, 512);

    // Calibration: dB SPL = dBFS + K. The default K is from the mic's datasheet sensitivity (TDK T5837
    // datasheet rev 1.2: -37 dBFS at 94 dB SPL in normal mode, which the 2.048 MHz clock selects), assuming the
    // S3's PDM to PCM conversion maps the mic's full scale to 16-bit full scale (pcmGainDb 0). That gain isn't
    // documented: check against a meter on the board
    _sensDbfs = (float)deviceConfig.getDouble("sensDbfs", _sensDbfs);
    _pcmGainDb = (float)deviceConfig.getDouble("pcmGainDb", _pcmGainDb);
    _defaultCalOffsetX10 = (uint16_t)std::clamp<long>(lroundf((94.0f - _sensDbfs - _pcmGainDb) * 10), 0, 2000);

    // Speaker flag
    _synthDevice = deviceConfig.getString("synth", _synthDevice.c_str());
    _spkIdleMs = deviceConfig.getLong("spkIdleMs", _spkIdleMs);

    // Settings: config defaults, then the saved ones
    _settings.rateMs = std::clamp<uint32_t>((uint32_t)deviceConfig.getLong("rate", _settings.rateMs), MIN_RATE_MS, 10000);
    _settings.enable = deviceConfig.getBool("micOn", _settings.enable);
    _settings.wake = deviceConfig.getBool("wake", _settings.wake);
    _settings.wakeSens = (uint8_t)std::clamp<long>(deviceConfig.getLong("wakeSens", _settings.wakeSens), 0, 100);
    _wakeModelPath = deviceConfig.getString("wakeModel", _wakeModelPath.c_str());
    _powerDevice = deviceConfig.getString("power", _powerDevice.c_str());
    _wakeHoldoffFrames = (uint32_t)std::clamp<long>(deviceConfig.getLong("wakeHoldoff", _wakeHoldoffFrames), 0, 1000);
    _settings.calOffsetX10 = _defaultCalOffsetX10;
    loadSettings();

    // Level meter
    _meter.init(_sampleRate, _settings.rateMs, _settings.calOffsetX10 / 10.0f);

    // Initial status
    _sharedSettings = _settings;
    formStatus(_status);
    _statusChangeMs = millis();

    // Capture task
    if (xTaskCreatePinnedToCore(taskEntry, "PanicButtonMic", _taskStack, this, _taskPriority, &_taskHandle, _taskCore) != pdPASS)
    {
        LOG_E(MODULE_PREFIX, "setup task create FAILED");
        _taskHandle = nullptr;
        return;
    }

    LOG_I(MODULE_PREFIX, "setup clk %d data %d i2sPort %d rate %dHz pdmClk %dHz slot %s core %d prio %d dma %dx%d "
                "K %.1fdB (default %.1f) pubMs %d enable %d",
                _clkPin, _dataPin, _i2sPort, (int)_sampleRate, (int)pdmClockHz(), _rightSlot ? "R" : "L",
                _taskCore, _taskPriority, (int)_dmaDescs, (int)_dmaFrames, _settings.calOffsetX10 / 10.0f,
                _defaultCalOffsetX10 / 10.0f, (int)_settings.rateMs, _settings.enable);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Loop: the speaker flag, new results from the capture task, publish (no blocking)
void PanicButtonMic::loop()
{
    if (!_taskHandle)
        return;
    uint32_t nowMs = millis();
    checkSpeaker(nowMs);
    _spkShared = _spk;

    // The power device's standby: capture stops (I2S0 released, the mic's clock off) until it wakes
    if (Raft::isTimeout(nowMs, _lastStandbyCheckMs, 500))
    {
        _lastStandbyCheckMs = nowMs;
        bool valid = false;
        bool standby = (namedValue(_powerDevice, "standby", valid) != 0) && valid;
        if (standby != _standby)
        {
            _standby = standby;
            applySettings();
            LOG_I(MODULE_PREFIX, "%s", _standby ? "standby: capture stopped" : "awake: capture resumed");
        }
    }

    // The wake word model: loaded when wanted and not yet loaded (the file system mounts after setup), a few
    // tries 5 s apart; reloaded on request (a new model file)
    if (_wakeReloadWanted && !_wakeTestBusy)
    {
        _wakeReloadWanted = false;
        unloadWake();
        _wakeLoadTries = 0;
    }
    if (_settings.wake && !_pWake && (_wakeLoadTries < 4) && (nowMs > 3000) && Raft::isTimeout(nowMs, _wakeLoadRetryMs, 5000))
    {
        _wakeLoadRetryMs = nowMs;
        _wakeLoadTries++;
        loadWake();
    }
    if (_wakeTestFile.length() && !_wakeTestBusy)
    {
        _wakeTestBusy = true;
        if (xTaskCreatePinnedToCore(wakeTestEntry, "wakeTest", 6144, this, 2, nullptr, 1) != pdPASS)
        {
            _wakeTestResult = R"({"error":"task"})";
            _wakeTestBusy = false;
            _wakeTestFile = "";
        }
    }

    // New results?
    uint32_t snapGen;
    Snapshot snap;
    portENTER_CRITICAL(&_lock);
    snapGen = _snapGen;
    if (snapGen != _lastSnapGen)
        snap = _sharedSnap;
    portEXIT_CRITICAL(&_lock);
    if (snapGen != _lastSnapGen)
    {
        _lastSnapGen = snapGen;
        // A new report, or capture starting or stopping, is published at once (the meter makes
        // reports at the rate set, so this is the publishing rate too)
        if ((snap.rep.seq != _snap.rep.seq) || (snap.running != _snap.running))
            _pendingPublish = true;
        if (snap.wakeCount != _snap.wakeCount)
        {
            _pendingPublish = true;
            LOG_I(MODULE_PREFIX, "wake word heard (%u, score %.3f, %u us)", (unsigned)snap.wakeCount, snap.wakeScoreX1000 / 1000.0f, (unsigned)snap.wakeInferUs);
        }
        _snap = snap;
        _haveReadings = true;
    }
    if (_pendingPublish)
        publish(nowMs);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Speaker flag: set while the synth is sounding (the speaker on the board then dominates the mic)
void PanicButtonMic::checkSpeaker(uint32_t nowMs)
{
    if (!Raft::isTimeout(nowMs, _lastSpkCheckMs, _spkCheckMs))
        return;
    _lastSpkCheckMs = nowMs;
    bool valid = false;
    double idleMs = namedValue(_synthDevice, "idleMs", valid);
    bool spk = valid && (idleMs < _spkIdleMs);
    if (spk != _spk)
    {
        _spk = spk;
        _pendingPublish = true;
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief A named value of another device (via DeviceManager: "device.param")
double PanicButtonMic::namedValue(const String& device, const char* pParam, bool& isValid) const
{
    isValid = false;
    if (!_pDeviceManager || (device.length() == 0))
        return 0;
    return _pDeviceManager->getNamedValue((device + "." + pParam).c_str(), isValid);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Hand the settings to the capture task
void PanicButtonMic::applySettings()
{
    portENTER_CRITICAL(&_lock);
    _sharedSettings = _settings;
    if (_suspended || _standby)
        _sharedSettings.enable = false;
    _settingsGen++;
    portEXIT_CRITICAL(&_lock);
    if (_taskHandle)
        xTaskNotifyGive(_taskHandle);       // wakes it if it is idle (mic off)
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Lend the microphone out: capture stops and I2S0 is released (the task sees enable off)
void PanicButtonMic::suspend()
{
    if (_suspended)
        return;
    _suspended = true;
    applySettings();
    LOG_I(MODULE_PREFIX, "suspended (microphone lent out)");
}

void PanicButtonMic::resume()
{
    if (!_suspended)
        return;
    _suspended = false;
    applySettings();
    LOG_I(MODULE_PREFIX, "resumed");
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Capture task
void PanicButtonMic::taskEntry(void* pArg)
{
    ((PanicButtonMic*)pArg)->taskLoop();
    vTaskDelete(nullptr);
}

void PanicButtonMic::taskLoop()
{
    // The read buffer: private audio, wiped after every read
    int16_t samples[512];
    const uint32_t readSamples = std::min<uint32_t>(_readSamples, sizeof(samples) / sizeof(samples[0]));
    uint32_t settingsGen = 0xffffffff;
    Settings settings;
    Snapshot snap;
    uint32_t lastPubSeq = 0;
    bool lastPubRunning = false;
    uint32_t lastLoadPubMs = 0;
    uint32_t loadPermille = 0;
    uint32_t overrunsAtReport = _overruns;
    panicbuttonmic::WakeWord* pWake = nullptr;
    uint32_t lastPubWake = 0;
    uint32_t lastWakeDets = 0;

    while (!_taskStop)
    {
        // Settings from the main task
        bool newSettings = false;
        portENTER_CRITICAL(&_lock);
        if (_settingsGen != settingsGen)
        {
            settingsGen = _settingsGen;
            settings = _sharedSettings;
            if (pWake != _pWakeShared)
                lastWakeDets = _pWakeShared ? _pWakeShared->detections() : 0;
            pWake = _pWakeShared;
            newSettings = true;
        }
        portEXIT_CRITICAL(&_lock);
        _taskSettingsGenSeen = settingsGen;
        if (newSettings)
        {
            _meter.setReportIntervalMs(settings.rateMs);
            _meter.setCalOffsetDb(settings.calOffsetX10 / 10.0f);
            if (pWake)
                pWake->setSensitivity(settings.wakeSens);
        }

        // Mic off: release I2S0 (the mic's clock stops and it sleeps) and wait
        if (!settings.enable)
        {
            if (_rxChan)
                stopCapture();
            snap.running = false;
            snap.rep = LevelMeter::Report();
            snap.overload = false;
            snap.loadPermille = 0;
        }
        else if (!_rxChan)
        {
            // Start (retried every second if it fails)
            if (!startCapture(snap))
            {
                snap.running = false;
                snap.startFails++;
            }
            else
            {
                snap.running = true;
            }
        }

        // Read and analyse
        bool newReport = false;
        if (_rxChan)
        {
            size_t bytesRead = 0;
            esp_err_t err = i2s_channel_read(_rxChan, samples, readSamples * sizeof(int16_t), &bytesRead, pdMS_TO_TICKS(200));
            if ((err != ESP_OK) || (bytesRead == 0))
            {
                snap.readErrors++;
            }
            else
            {
                uint32_t numSamples = bytesRead / sizeof(int16_t);
                int64_t startUs = esp_timer_get_time();
                newReport = _meter.process(samples, numSamples);
                // The wake word detector hears the same block; nothing of the audio leaves it
                if (pWake && settings.wake)
                {
                    pWake->setPaused(_spkShared, _wakeHoldoffFrames);
                    pWake->feed(samples, numSamples);
                    if (pWake->inferenceDue() && _inferTaskHandle)
                        xTaskNotifyGive(_inferTaskHandle);
                    uint32_t dets = pWake->detections();
                    if (dets != lastWakeDets)
                    {
                        lastWakeDets = dets;
                        snap.wakeCount++;
                        snap.wakeMs = millis();
                    }
                    snap.wakeRunning = true;
                    snap.wakeScoreX1000 = (uint16_t)(pWake->lastScore() * 1000.0f);
                    snap.wakeInferUs = pWake->lastInferUs();
                    snap.wakeMaxUs = pWake->maxInferUs();
                }
                else
                    snap.wakeRunning = false;
                uint32_t procUs = (uint32_t)(esp_timer_get_time() - startUs);
                memset(samples, 0, bytesRead);

                // Load: analysis time against the audio time it covers (smoothed, permille)
                uint32_t blockUs = (uint32_t)((uint64_t)numSamples * 1000000ULL / _sampleRate);
                uint32_t permille = blockUs ? (uint32_t)((uint64_t)procUs * 1000 / blockUs) : 0;
                loadPermille = (loadPermille * 15 + permille) / 16;
                snap.loadPermille = (uint16_t)std::min<uint32_t>(loadPermille, 65535);
                snap.maxProcUs = std::max(snap.maxProcUs, procUs);
            }
        }

        // Results to the main task: on a report or a change of state (and the load now and then)
        // (overload: audio was lost to I2S receive overruns since the last report)
        snap.overruns = _overruns;
        if (newReport)
        {
            snap.rep = _meter.report();
            snap.overload = snap.overruns != overrunsAtReport;
            overrunsAtReport = snap.overruns;
        }
        uint32_t nowMs = millis();
        if ((snap.rep.seq != lastPubSeq) || (snap.running != lastPubRunning) ||
                (snap.wakeCount != lastPubWake) || Raft::isTimeout(nowMs, lastLoadPubMs, 1000))
        {
            lastPubSeq = snap.rep.seq;
            lastPubRunning = snap.running;
            lastPubWake = snap.wakeCount;
            lastLoadPubMs = nowMs;
            portENTER_CRITICAL(&_lock);
            _sharedSnap = snap;
            _snapGen++;
            portEXIT_CRITICAL(&_lock);
        }

        // Idle while off, or after a failed start
        if (!_rxChan)
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(settings.enable ? 1000 : 500));
    }

    // Stopping
    if (_rxChan)
        stopCapture();
    memset(samples, 0, sizeof(samples));
    _taskExited = true;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Start capture: I2S port in PDM RX mode (PCM out of the S3's PDM to PCM filter), mono, 16 bit
bool PanicButtonMic::startCapture(Snapshot& snap)
{
    i2s_chan_config_t chanCfg = I2S_CHANNEL_DEFAULT_CONFIG(_i2sPort, I2S_ROLE_MASTER);
    chanCfg.dma_desc_num = _dmaDescs;
    chanCfg.dma_frame_num = _dmaFrames;
    esp_err_t err = i2s_new_channel(&chanCfg, nullptr, &_rxChan);
    if (err != ESP_OK)
    {
        snap.startErr = err;
        _rxChan = nullptr;
        LOG_W(MODULE_PREFIX, "startCapture i2s_new_channel port %d failed %s", _i2sPort, esp_err_to_name(err));
        return false;
    }

    i2s_pdm_rx_config_t pdmCfg = {};
    pdmCfg.clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(_sampleRate);
    pdmCfg.clk_cfg.dn_sample_mode = _dsr16 ? I2S_PDM_DSR_16S : I2S_PDM_DSR_8S;
    pdmCfg.slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
    pdmCfg.slot_cfg.slot_mask = _rightSlot ? I2S_PDM_SLOT_RIGHT : I2S_PDM_SLOT_LEFT;
    pdmCfg.gpio_cfg.clk = (gpio_num_t)_clkPin;
    pdmCfg.gpio_cfg.din = (gpio_num_t)_dataPin;
    pdmCfg.gpio_cfg.invert_flags.clk_inv = _clkInvert ? 1 : 0;
    err = i2s_channel_init_pdm_rx_mode(_rxChan, &pdmCfg);
    if (err == ESP_OK)
    {
        i2s_event_callbacks_t cbs = {};
        cbs.on_recv_q_ovf = onRecvQueueOverflow;
        err = i2s_channel_register_event_callback(_rxChan, &cbs, this);
    }
    if (err == ESP_OK)
        err = i2s_channel_enable(_rxChan);
    if (err != ESP_OK)
    {
        snap.startErr = err;
        LOG_W(MODULE_PREFIX, "startCapture PDM RX init failed %s", esp_err_to_name(err));
        i2s_del_channel(_rxChan);
        _rxChan = nullptr;
        return false;
    }

    // A fresh meter (it ignores the first 100 ms while the mic wakes)
    _meter.clear();
    snap.startErr = 0;
    LOG_I(MODULE_PREFIX, "capture started");
    return true;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Stop capture: release the I2S port, hold the mic's clock low (the mic sleeps), wipe the meter
void PanicButtonMic::stopCapture()
{
    if (_rxChan)
    {
        i2s_channel_disable(_rxChan);
        i2s_del_channel(_rxChan);
        _rxChan = nullptr;
    }
    if (_clkPin >= 0)
    {
        gpio_reset_pin((gpio_num_t)_clkPin);
        gpio_set_direction((gpio_num_t)_clkPin, GPIO_MODE_OUTPUT);
        gpio_set_level((gpio_num_t)_clkPin, 0);
    }
    _meter.clear();
    LOG_I(MODULE_PREFIX, "capture stopped");
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief I2S ISR: the receive queue overflowed (the task fell behind; the oldest audio was dropped)
bool IRAM_ATTR PanicButtonMic::onRecvQueueOverflow(i2s_chan_handle_t handle, i2s_event_data_t* pEvent, void* pUserCtx)
{
    PanicButtonMic* pThis = (PanicButtonMic*)pUserCtx;
    pThis->_overruns = pThis->_overruns + 1;
    return false;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Publish: the status for devjson/devbin and to the subscriber (scripts and other firmware)
void PanicButtonMic::publish(uint32_t nowMs)
{
    _pendingPublish = false;
    std::vector<uint8_t> status;
    formStatus(status);
    if (status == _status)
        return;
    _status.swap(status);
    _statusChangeMs = nowMs;
    if (_dataChangeCB)
    {
        // As a bus device's poll result: a big-endian timestamp (POLL_RESULT_RESOLUTION_US units) then the data
        std::vector<uint8_t> data;
        uint16_t timeVal = (uint16_t)((nowMs * 1000ULL / DevicePollingInfo::POLL_RESULT_RESOLUTION_US) & 0xffff);
        data.push_back(timeVal >> 8);
        data.push_back(timeVal & 0xff);
        data.insert(data.end(), _status.begin(), _status.end());
        _dataChangeCB(getDeviceTypeIndex(), std::move(data), _pDataChangeCBInfo);
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Subscriber for the device's data (DeviceManager installs one dispatcher and shares it)
void PanicButtonMic::registerForDeviceData(RaftDeviceDataChangeCB dataChangeCB, uint32_t minTimeBetweenReportsMs,
            const void* pCallbackInfo)
{
    _dataChangeCB = dataChangeCB;
    _pDataChangeCBInfo = pCallbackInfo;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Binary command (an action): opcode then values. Settings are saved in NVS
RaftRetCode PanicButtonMic::sendCmdBinary(uint32_t formatCode, const uint8_t* pData, uint32_t dataLen)
{
    if (!pData || (dataLen == 0))
        return RAFT_INVALID_DATA;
    switch (pData[0])
    {
        case CMD_RATE:
            if (dataLen < 3) return RAFT_INVALID_DATA;
            _settings.rateMs = std::clamp<uint32_t>((uint32_t)(pData[1] | (pData[2] << 8)), MIN_RATE_MS, 10000);
            break;
        case CMD_CAL_OFFSET:
            if (dataLen < 3) return RAFT_INVALID_DATA;
            _settings.calOffsetX10 = std::min<uint16_t>((uint16_t)(pData[1] | (pData[2] << 8)), 2000);
            _settings.calSet = true;
            break;
        case CMD_ENABLE:
            if (dataLen < 2) return RAFT_INVALID_DATA;
            _settings.enable = pData[1] != 0;
            LOG_I(MODULE_PREFIX, "mic %s", _settings.enable ? "on" : "off");
            break;
        case CMD_WAKE:
            if (dataLen < 2) return RAFT_INVALID_DATA;
            _settings.wake = pData[1] != 0;
            _wakeLoadTries = 0;
            LOG_I(MODULE_PREFIX, "wake word %s", _settings.wake ? "on" : "off");
            break;
        case CMD_WAKE_SENS:
            if (dataLen < 2) return RAFT_INVALID_DATA;
            _settings.wakeSens = std::min<uint8_t>(pData[1], 100);
            break;
        default:
            return RAFT_INVALID_OPERATION;
    }
    applySettings();
    saveSettings();
    return RAFT_OK;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Saved settings. K is kept with the PDM clock it was set at (the mic's sensitivity depends on its mode,
///        which the clock selects): at a different clock the default K is used
void PanicButtonMic::loadSettings()
{
    _settings.rateMs = std::clamp<uint32_t>((uint32_t)_savedSettings.getLong("rate", _settings.rateMs), MIN_RATE_MS, 10000);
    _settings.enable = _savedSettings.getBool("en", _settings.enable);
    _settings.wake = _savedSettings.getBool("wake", _settings.wake);
    _settings.wakeSens = (uint8_t)std::clamp<long>(_savedSettings.getLong("wakeSens", _settings.wakeSens), 0, 100);
    long calX10 = _savedSettings.getLong("cal", -1);
    uint32_t calPdmHz = (uint32_t)_savedSettings.getLong("calHz", 0);
    if (calX10 >= 0)
    {
        if (calPdmHz == pdmClockHz())
        {
            _settings.calOffsetX10 = (uint16_t)std::clamp<long>(calX10, 0, 2000);
            _settings.calSet = _savedSettings.getBool("calSet", false);
        }
        else
            LOG_W(MODULE_PREFIX, "saved calOffset %.1fdB was set at a PDM clock of %dHz, now %dHz: using the default",
                        calX10 / 10.0f, (int)calPdmHz, (int)pdmClockHz());
    }
}

void PanicButtonMic::saveSettings()
{
    char json[180];
    snprintf(json, sizeof(json), R"({"rate":%d,"cal":%d,"calHz":%d,"calSet":%d,"en":%d,"wake":%d,"wakeSens":%d})",
                (int)_settings.rateMs, _settings.calOffsetX10,
                (int)pdmClockHz(), _settings.calSet ? 1 : 0, _settings.enable ? 1 : 0, _settings.wake ? 1 : 0, _settings.wakeSens);
    if (!_savedSettings.setJsonDoc(json))
        LOG_W(MODULE_PREFIX, "saveSettings failed");
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Named values: seq, status, level, rms, peak (dB), clipCount; and spk, on, loadPct and the wake word's
///        (the LEDs' sound gauge reads level)
double PanicButtonMic::getNamedValue(const char* pParam, bool& isFresh) const
{
    isFresh = _haveReadings && _snap.running;
    String param(pParam ? pParam : "");
    const LevelMeter::Report& r = _snap.rep;
    if (param.equalsIgnoreCase("level")) return r.levelDb;
    if (param.equalsIgnoreCase("rms")) return r.rmsDb;
    if (param.equalsIgnoreCase("peak")) return r.peakDb;
    if (param.equalsIgnoreCase("clipCount")) return r.clipped;
    if (param.equalsIgnoreCase("seq")) return r.seq & 0xff;
    isFresh = _haveReadings;
    if (param.equalsIgnoreCase("status")) return statusBits();
    if (param.equalsIgnoreCase("spk")) return _spk ? 1 : 0;
    if (param.equalsIgnoreCase("on")) return _snap.running ? 1 : 0;
    if (param.equalsIgnoreCase("loadPct")) return _snap.loadPermille / 10.0;
    if (param.equalsIgnoreCase("wake")) return _snap.wakeCount;
    if (param.equalsIgnoreCase("wakeMs")) return _snap.wakeMs;
    if (param.equalsIgnoreCase("wakeScore")) return _snap.wakeScoreX1000 / 1000.0;
    if (param.equalsIgnoreCase("wakeOn")) return (_settings.wake && _pWake && _snap.wakeRunning) ? 1 : 0;
    if (param.equalsIgnoreCase("wakeWanted")) return _settings.wake ? 1 : 0;
    if (param.equalsIgnoreCase("wakeLoaded")) return _pWake ? 1 : 0;
    if (param.equalsIgnoreCase("wakeSens")) return _settings.wakeSens;
    if (param.equalsIgnoreCase("wakeUs")) return _snap.wakeInferUs;
    if (param.equalsIgnoreCase("wakeMaxUs")) return _snap.wakeMaxUs;
    if (param.equalsIgnoreCase("wakeTestBusy")) return _wakeTestBusy ? 1 : 0;
    isFresh = false;
    return 0;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Status bits: clipping, calibrated, running, audio lost, speaker sounding
uint8_t PanicButtonMic::statusBits() const
{
    uint8_t bits = 0;
    if (_snap.rep.clipped > 0)
        bits |= STATUS_CLIP;
    if (_settings.calSet)
        bits |= STATUS_CAL_VALID;
    if (_snap.running)
        bits |= STATUS_RUNNING;
    if (_snap.overload)
        bits |= STATUS_OVERLOAD;
    if (_spk)
        bits |= STATUS_SPK;
    return bits;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Form the status bytes (layout matches resp in getDeviceTypeRecord): seq, status bits, then level, rms and
///        peak in tenths of a dB (int16 LE) and the clipped sample count (B)
void PanicButtonMic::formStatus(std::vector<uint8_t>& status) const
{
    const LevelMeter::Report& r = _snap.rep;
    status.clear();
    status.push_back((uint8_t)(r.seq & 0xff));
    status.push_back(statusBits());
    for (float db : {r.levelDb, r.rmsDb, r.peakDb})
    {
        int16_t tenths = (int16_t)lroundf(db * 10);
        status.push_back((uint8_t)(tenths & 0xff));
        status.push_back((uint8_t)((tenths >> 8) & 0xff));
    }
    status.push_back((uint8_t)std::min<uint32_t>(r.clipped, 255));
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Status JSON (as other direct-connect devices: hex of timestamp + status)
String PanicButtonMic::getStatusJSON() const
{
    std::vector<uint8_t> data;
    uint16_t timeVal = (uint16_t)(_statusChangeMs & 0xFFFF);
    data.push_back(timeVal >> 8);
    data.push_back(timeVal & 0xff);
    data.insert(data.end(), _status.begin(), _status.end());
    return "{\"" + String(getDeviceID().getAddress()) + "\":{\"x\":\"" + Raft::getHexStr(data.data(), data.size()) +
            "\",\"_i\":\"" + String(getDeviceTypeIndex()) + "\"}}";
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Status binary (devbin)
std::vector<uint8_t> PanicButtonMic::getStatusBinary() const
{
    std::vector<uint8_t> data;
    uint16_t timeVal = (uint16_t)(_statusChangeMs & 0xFFFF);
    data.push_back(timeVal >> 8);
    data.push_back(timeVal & 0xff);
    data.insert(data.end(), _status.begin(), _status.end());
    std::vector<uint8_t> binBuf;
    genBinaryDataMsg(binBuf, getDeviceTypeIndex(), DeviceOnlineState::ONLINE, 0, data);
    return binBuf;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Debug JSON (state and load only - never audio)
String PanicButtonMic::getDebugJSON(bool includeBraces) const
{
    char buf[1200 + 400];
    snprintf(buf, sizeof(buf), R"("on":%d,"en":%d,"loadPct":%.1f,"maxProcUs":%d,"overruns":%d,"readErrs":%d,)"
                R"("startErr":%d,"startFails":%d,"pdmHz":%d,"rateMs":%d,"K":%.1f,"Kdef":%.1f,)"
                R"("level":%.1f,"spk":%d,"sub":%d,)"
                R"("wake":{"on":%d,"loaded":%d,"count":%d,"score":%.3f,"us":%d,"maxUs":%d,"sens":%d,"err":"%s","test":%s})",
                _snap.running ? 1 : 0, _settings.enable ? 1 : 0, _snap.loadPermille / 10.0f, (int)_snap.maxProcUs,
                (int)_snap.overruns, (int)_snap.readErrors, (int)_snap.startErr, (int)_snap.startFails,
                (int)pdmClockHz(), (int)_settings.rateMs, _settings.calOffsetX10 / 10.0f,
                _defaultCalOffsetX10 / 10.0f, _snap.rep.levelDb, _spk ? 1 : 0, _dataChangeCB ? 1 : 0,
                _settings.wake ? 1 : 0, _pWake ? 1 : 0, (int)_snap.wakeCount, _snap.wakeScoreX1000 / 1000.0f, (int)_snap.wakeInferUs,
                (int)_snap.wakeMaxUs, _settings.wakeSens, _wakeLoadErr.c_str(), _wakeTestResult.length() ? _wakeTestResult.c_str() : "null");
    return includeBraces ? "{" + String(buf) + "}" : String(buf);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Device info timestamp - changes when the status changes (triggers publishing)
uint32_t PanicButtonMic::getDeviceInfoTimestampMs(bool includeElemOnlineStatusChanges, bool includePollDataUpdates) const
{
    return _statusChangeMs;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Device type record: status attributes and actions
bool PanicButtonMic::getDeviceTypeRecord(DeviceTypeRecordDynamic& devTypeRec) const
{
    char infoJson[2800];
    int len = snprintf(infoJson, sizeof(infoJson),
        R"~({"name":"PanicButton Mic","desc":"Sound level and the wake word. Privacy: no audio is ever stored or sent by this device - only levels and counts",)~"
        R"~("manu":"Rob Dobson","type":"PanicButtonMic","clas":["SND"],)~"
        R"~("resp":{"b":%u,"a":[)~"
            R"~({"n":"level","at":2,"t":"<h","u":"dB","r":[-120.0,150.0],"d":10,"f":".1f","o":"float"},)~"
            R"~({"n":"rms","at":4,"t":"<h","u":"dB","r":[-120.0,150.0],"d":10,"f":".1f","o":"float"},)~"
            R"~({"n":"peak","at":6,"t":"<h","u":"dB","r":[-120.0,150.0],"d":10,"f":".1f","o":"float"},)~"
            R"~({"n":"clipCount","at":8,"t":"B","r":[0,255],"f":"d","o":"uint8"},)~"
            R"~({"n":"seq","at":0,"t":"B","r":[0,255],"f":"d","o":"uint8","vs":false},)~"
            R"~({"n":"status","at":1,"t":"B","r":[0,255],"f":"02x","o":"uint8","vs":false})~"
        R"~(]},)~"
        R"~("actions":[)~"
            R"~({"n":"rate","t":"<H","w":"01","r":[%u,10000],"d":%u,"desc":"Report interval (ms)"},)~"
            R"~({"n":"calOffset","t":"<H","w":"04","r":[0,2000],"d":%u,"desc":"Calibration K in 0.1 dB (dB SPL = dBFS + K)"},)~"
            R"~({"n":"enable","t":"B","w":"05","r":[0,1],"d":%u,"desc":"Mic on (0 turns it off)"})~"
        R"~(]})~",
        (unsigned)STATUS_LEN, (unsigned)MIN_RATE_MS, (unsigned)_settings.rateMs,
        (unsigned)_settings.calOffsetX10, _settings.enable ? 1u : 0u);
    if ((len < 0) || ((size_t)len >= sizeof(infoJson)))
    {
        LOG_E(MODULE_PREFIX, "getDeviceTypeRecord record too long (%d of %d)", len, (int)sizeof(infoJson));
        return false;
    }

    devTypeRec = DeviceTypeRecordDynamic(getConfiguredDeviceType().c_str(), "", "", "", "", STATUS_LEN, infoJson, nullptr);
    return true;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Wake word: the detector's memory is PSRAM (the activations are ~100 KB each; internal RAM is scarce)
void* PanicButtonMic::psramAlloc(size_t size)
{
    void* p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(size);
}

void PanicButtonMic::psramFree(void* p)
{
    heap_caps_free(p);
}

uint32_t PanicButtonMic::clockUs()
{
    return (uint32_t)esp_timer_get_time();
}

/// @brief Hand the task the detector to feed (nullptr: none) and wait until it has seen the change
void PanicButtonMic::shareWake(panicbuttonmic::WakeWord* pWake)
{
    uint32_t gen;
    portENTER_CRITICAL(&_lock);
    _pWakeShared = pWake;
    _sharedSettings = _settings;
    if (_suspended || _standby)
        _sharedSettings.enable = false;
    _settingsGen++;
    gen = _settingsGen;
    portEXIT_CRITICAL(&_lock);
    if (_taskHandle)
        xTaskNotifyGive(_taskHandle);
    for (int i = 0; (i < 50) && (_taskSettingsGenSeen != gen) && !_taskExited; i++)
        vTaskDelay(pdMS_TO_TICKS(10));
}

/// @brief Load the model file (main task) and give it to the capture task
void PanicButtonMic::loadWake()
{
    FILE* pFile = fopen(_wakeModelPath.c_str(), "rb");
    if (!pFile)
    {
        _wakeLoadErr = "no model file " + _wakeModelPath;
        LOG_W(MODULE_PREFIX, "wake word: can't open %s (try %u)", _wakeModelPath.c_str(), (unsigned)_wakeLoadTries);
        return;
    }
    fseek(pFile, 0, SEEK_END);
    long len = ftell(pFile);
    fseek(pFile, 0, SEEK_SET);
    uint8_t* pData = (len > 0) && (len < 4000000) ? (uint8_t*)psramAlloc(len) : nullptr;
    bool ok = pData && (fread(pData, 1, len, pFile) == (size_t)len);
    fclose(pFile);
    if (!ok)
    {
        psramFree(pData);
        _wakeLoadErr = "can't read the model file";
        LOG_W(MODULE_PREFIX, "wake word: can't read %s (%ld bytes)", _wakeModelPath.c_str(), len);
        return;
    }
    panicbuttonmic::WakeWord* pWake = new panicbuttonmic::WakeWord(psramAlloc, psramFree);
    const char* pErr = nullptr;
    if (!pWake || !pWake->load(pData, len, &pErr))
    {
        _wakeLoadErr = pErr ? pErr : "load failed";
        LOG_W(MODULE_PREFIX, "wake word: %s", _wakeLoadErr.c_str());
        delete pWake;
        psramFree(pData);
        _wakeLoadTries = 10;        // no point trying this file again
        return;
    }
    psramFree(pData);
    pWake->setClock(clockUs);
    pWake->setSensitivity(_settings.wakeSens);
    pWake->setLock(wakeLock, wakeUnlock, this);
    pWake->setSynchronous(false);
    if (!_inferTaskHandle)
    {
        if (xTaskCreatePinnedToCore(inferTaskEntry, "wakeInfer", 4096, this, 1, &_inferTaskHandle, 1) != pdPASS)
        {
            _inferTaskHandle = nullptr;
            pWake->setSynchronous(true);        // no task: the capture task runs the model itself
            LOG_W(MODULE_PREFIX, "wake word: no inference task, running in the capture task");
        }
    }
    _pWake = pWake;
    _pWakeInfer = pWake;
    _wakeLoadErr = "";
    const panicbuttonmic::WakeWord::Params& p = pWake->params();
    LOG_I(MODULE_PREFIX, "wake word model %s: %u weights, %u KB, %u mel x %u frames, every %u frames, threshold %.2f (sens %u)",
                _wakeModelPath.c_str(), (unsigned)pWake->numWeights(), (unsigned)(pWake->memoryBytes() / 1024), (unsigned)p.numMel,
                (unsigned)p.numFrames, (unsigned)p.strideHops, pWake->threshold(), _settings.wakeSens);
    shareWake(pWake);
}

void PanicButtonMic::unloadWake()
{
    if (!_pWake)
        return;
    shareWake(nullptr);
    _pWakeInfer = nullptr;
    for (int i = 0; (i < 100) && _inferBusy; i++)
        vTaskDelay(pdMS_TO_TICKS(10));
    delete _pWake;
    _pWake = nullptr;
}

/// @brief The inference task: woken by the capture task when a window is due, runs the model (tens of ms)
void PanicButtonMic::inferTaskEntry(void* pArg)
{
    ((PanicButtonMic*)pArg)->inferTaskLoop();
    vTaskDelete(nullptr);
}

void PanicButtonMic::inferTaskLoop()
{
    while (!_inferTaskStop)
    {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(250));
        // Busy is raised before the pointer is read, so unloadWake() (which clears the pointer, then waits for busy
        // to drop) never deletes a detector this task is about to use
        _inferBusy = true;
        panicbuttonmic::WakeWord* pWake = _pWakeInfer;
        if (pWake && pWake->inferenceDue())
            pWake->runInference();
        _inferBusy = false;
        // Always a tick off between inferences: a model slower than the window rate would otherwise keep this task
        // runnable without a break and starve the idle task (the task watchdog) and the web server on this core
        vTaskDelay(1);
    }
}

/// @brief JSON commands: {"wake":0/1}, {"wakeSens":0-100}, {"wakeReload":1} (after a new model file is uploaded),
///        {"wakeTest":"/local/x.wav"} (a 16 kHz 16-bit mono WAV through a fresh detector; the scores appear in the
///        debug JSON's wake.test and in /local/wake_test.json)
RaftRetCode PanicButtonMic::sendCmdJSON(const char* jsonCmd)
{
    if (!jsonCmd)
        return RAFT_INVALID_DATA;
    RaftJson cmd(jsonCmd, false);
    bool changed = false;
    if (cmd.contains("wake"))
    {
        _settings.wake = cmd.getBool("wake", false);
        _wakeLoadTries = 0;
        LOG_I(MODULE_PREFIX, "wake word %s", _settings.wake ? "on" : "off");
        changed = true;
    }
    if (cmd.contains("wakeSens"))
    {
        _settings.wakeSens = (uint8_t)std::clamp<long>(cmd.getLong("wakeSens", _settings.wakeSens), 0, 100);
        changed = true;
    }
    if (cmd.getBool("wakeReload", false))
    {
        _wakeReloadWanted = true;
        changed = true;
    }
    String test = cmd.getString("wakeTest", "");
    if (test.length())
    {
        if (_wakeTestBusy)
            return RAFT_BUSY;
        _wakeTestFile = test;
        _wakeTestResult = "";
        return RAFT_OK;
    }
    if (!changed)
        return RAFT_INVALID_DATA;
    applySettings();
    saveSettings();
    return RAFT_OK;
}

/// @brief The test task: the file in the device's own 256-sample blocks through a detector of its own
void PanicButtonMic::wakeTestEntry(void* pArg)
{
    ((PanicButtonMic*)pArg)->wakeTestTask();
    vTaskDelete(nullptr);
}

namespace
{
struct WakeTrace
{
    String hops;
    String scores;
};
void wakeTraceCB(void* pArg, uint32_t frameIdx, float score)
{
    WakeTrace* pT = (WakeTrace*)pArg;
    pT->hops += (pT->hops.length() ? "," : "") + String(frameIdx);
    char buf[16];
    snprintf(buf, sizeof(buf), "%.6f", score);
    pT->scores += (pT->scores.length() ? "," : "") + String(buf);
}
}

void PanicButtonMic::wakeTestTask()
{
    String path = _wakeTestFile;
    String result;
    FILE* pFile = fopen(path.c_str(), "rb");
    uint8_t* pModel = nullptr;
    long modelLen = 0;
    FILE* pModelFile = fopen(_wakeModelPath.c_str(), "rb");
    if (pModelFile)
    {
        fseek(pModelFile, 0, SEEK_END);
        modelLen = ftell(pModelFile);
        fseek(pModelFile, 0, SEEK_SET);
        pModel = (modelLen > 0) ? (uint8_t*)psramAlloc(modelLen) : nullptr;
        if (pModel && (fread(pModel, 1, modelLen, pModelFile) != (size_t)modelLen))
        {
            psramFree(pModel);
            pModel = nullptr;
        }
        fclose(pModelFile);
    }
    panicbuttonmic::WakeWord* pWake = new panicbuttonmic::WakeWord(psramAlloc, psramFree);
    const char* pErr = nullptr;
    if (!pFile)
        result = R"({"error":"can't open )" + path + "\"}";
    else if (!pModel)
        result = R"({"error":"can't read the model file"})";
    else if (!pWake || !pWake->load(pModel, modelLen, &pErr))
        result = String(R"({"error":")") + (pErr ? pErr : "load") + "\"}";
    else
    {
        pWake->setClock(clockUs);
        pWake->setSensitivity(_settings.wakeSens);
        WakeTrace trace;
        pWake->setScoreCallback(wakeTraceCB, &trace);
        uint8_t hdr[44];
        fread(hdr, 1, 44, pFile);                       // a plain 44-byte header is assumed (as askFile)
        int16_t block[256];
        String dets;
        uint32_t startMs = millis();
        size_t got;
        while ((got = fread(block, sizeof(int16_t), 256, pFile)) > 0)
        {
            pWake->feed(block, got);
            if (pWake->takeDetection())
                dets += (dets.length() ? "," : "") + String(pWake->framesTotal() - 1);
            if ((pWake->framesTotal() % 64) == 0)
                vTaskDelay(1);                          // let the rest of the system breathe
        }
        result = "{\"hops\":[" + trace.hops + "],\"scores\":[" + trace.scores + "],\"detections\":[" + dets + "]," +
                 "\"threshold\":" + String(pWake->threshold(), 4) + ",\"inferences\":" + String(pWake->inferences()) +
                 ",\"maxInferUs\":" + String(pWake->maxInferUs()) + ",\"lastInferUs\":" + String(pWake->lastInferUs()) +
                 ",\"ms\":" + String(millis() - startMs) + ",\"memoryBytes\":" + String((uint32_t)pWake->memoryBytes()) + "}";
    }
    if (pFile)
        fclose(pFile);
    delete pWake;
    psramFree(pModel);
    FILE* pOut = fopen("/local/wake_test.json", "w");
    if (pOut)
    {
        fwrite(result.c_str(), 1, result.length(), pOut);
        fclose(pOut);
    }
    LOG_I(MODULE_PREFIX, "wake test %s: %s", path.c_str(), result.substring(0, 200).c_str());
    _wakeTestResult = result;
    _wakeTestFile = "";
    _wakeTestBusy = false;
}
