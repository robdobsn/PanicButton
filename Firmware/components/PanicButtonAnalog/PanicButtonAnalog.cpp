////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonAnalog.cpp
//
////////////////////////////////////////////////////////////////////////////////

#include "PanicButtonAnalog.h"
#include <algorithm>
#include "RaftUtils.h"
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "driver/gptimer.h"
#include "driver/ledc.h"
#include "hal/gpio_ll.h"
#include "soc/gpio_struct.h"
#include "soc/gpio_sig_map.h"
#include "esp_rom_gpio.h"
#include "esp_attr.h"

// LEDC resources for the emitter PWM (nothing else in this firmware uses LEDC)
static constexpr ledc_mode_t EMITTER_PWM_MODE = LEDC_LOW_SPEED_MODE;
static constexpr ledc_timer_t EMITTER_PWM_TIMER = LEDC_TIMER_3;
static constexpr uint32_t EMITTER_PWM_FIRST_CHANNEL = LEDC_CHANNEL_5;    // IR1-IR3 on channels 5-7 (low-speed mode,
                                                                        // whose output signals are LEDC_LS_SIG_OUT0_IDX + channel)
static constexpr uint32_t LEDC_SRC_CLK_HZ = 80000000;                   // APB, the fastest LEDC source

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief The one scanner
PanicButtonAnalog& PanicButtonAnalog::instance()
{
    static PanicButtonAnalog analog;
    return analog;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Configure and start the scan task
/// @note config keys (defaults are the v0.1 board's): adcPin (4), muxPins ([5,6,7], S0 first), emitterPins
///       ([21,47,48], IR1-IR3), irDigitalPins ([38,39], IR1-IR2), scanMs (20), settleUs (200), samples (4, per
///       reading), irEnable (0: the IR channels are skipped and the emitters stay off), irChannels ([1,1,1]: which of
///       IR1-IR3 are scanned; a channel that is off reads 0 and its emitter stays off), taskCore (0), taskPriority (3),
///       emitterPriority (22: the task's priority while an emitter is on), maxPulseUs (2000: longer pulses are counted),
///       emitterDutyPct ([100,100,100]: each emitter's PWM duty while pulsed, 1-100), emitterPwmHz (200000)
bool PanicButtonAnalog::begin(const RaftJsonIF& config)
{
    if (_running.load())
        return true;

    // Config
    _adcPin = config.getInt("adcPin", _adcPin);
    std::vector<int> pins;
    if (config.getArrayInts("muxPins", pins) && (pins.size() == 3))
        std::copy(pins.begin(), pins.end(), _muxPins);
    if (config.getArrayInts("emitterPins", pins) && (pins.size() == NUM_IR))
        std::copy(pins.begin(), pins.end(), _emitterPins);
    if (config.getArrayInts("irDigitalPins", pins) && (pins.size() == 2))
        std::copy(pins.begin(), pins.end(), _irDigitalPins);
    _scanMs = std::clamp<uint32_t>((uint32_t)config.getLong("scanMs", _scanMs), 5, 1000);
    _settleUs = std::clamp<uint32_t>((uint32_t)config.getLong("settleUs", _settleUs), 20, 2000);
    _samplesPerRead = std::clamp<uint32_t>((uint32_t)config.getLong("samples", _samplesPerRead), 1, 16);
    _irEnable = config.getBool("irEnable", false);
    std::vector<int> chans;
    if (config.getArrayInts("irChannels", chans) && (chans.size() == NUM_IR))
        for (uint32_t i = 0; i < NUM_IR; i++)
            _irChanEnable[i] = chans[i] != 0;
    _taskCore = config.getInt("taskCore", _taskCore);
    _taskPriority = config.getInt("taskPriority", _taskPriority);
    _emitterPriority = std::clamp<int>(config.getInt("emitterPriority", _emitterPriority), _taskPriority, configMAX_PRIORITIES - 2);
    _maxPulseUs = config.getLong("maxPulseUs", _maxPulseUs);
    std::vector<int> duty;
    if (config.getArrayInts("emitterDutyPct", duty) && (duty.size() == NUM_IR))
        for (uint32_t i = 0; i < NUM_IR; i++)
            _emitterDutyPct[i] = (uint8_t)std::clamp(duty[i], 1, 100);
    _emitterPwmHz = std::clamp<uint32_t>((uint32_t)config.getLong("emitterPwmHz", _emitterPwmHz), 1000, 400000);

    // Emitters off first (they must never be left on), then the IR digital inputs and the multiplexer select lines
    for (int pin : _emitterPins)
    {
        if (pin < 0)
            continue;
        gpio_reset_pin((gpio_num_t)pin);
        gpio_set_direction((gpio_num_t)pin, GPIO_MODE_OUTPUT);
        gpio_set_level((gpio_num_t)pin, 0);
    }
    for (int pin : _irDigitalPins)
    {
        if (pin < 0)
            continue;
        gpio_reset_pin((gpio_num_t)pin);
        gpio_set_direction((gpio_num_t)pin, GPIO_MODE_INPUT);
    }
    for (int pin : _muxPins)
    {
        if (pin < 0)
            continue;
        gpio_reset_pin((gpio_num_t)pin);
        gpio_set_direction((gpio_num_t)pin, GPIO_MODE_OUTPUT);
        gpio_set_level((gpio_num_t)pin, 0);
    }

    // ADC: the pin's unit and channel, 12 dB attenuation (to about 3.1 V), calibrated to mV
    adc_unit_t unit = ADC_UNIT_1;
    adc_channel_t channel = ADC_CHANNEL_0;
    if (adc_oneshot_io_to_channel(_adcPin, &unit, &channel) != ESP_OK)
    {
        LOG_E(MODULE_PREFIX, "begin adcPin %d is not an ADC pin", _adcPin);
        return false;
    }
    adc_oneshot_unit_init_cfg_t unitCfg = {};
    unitCfg.unit_id = unit;
    unitCfg.ulp_mode = ADC_ULP_MODE_DISABLE;
    adc_oneshot_unit_handle_t adcHandle = nullptr;
    if (adc_oneshot_new_unit(&unitCfg, &adcHandle) != ESP_OK)
    {
        LOG_E(MODULE_PREFIX, "begin ADC unit %d init failed", (int)unit);
        return false;
    }
    adc_oneshot_chan_cfg_t chanCfg = {};
    chanCfg.atten = ADC_ATTEN_DB_12;
    chanCfg.bitwidth = ADC_BITWIDTH_DEFAULT;
    adc_oneshot_config_channel(adcHandle, channel, &chanCfg);
    adc_cali_handle_t caliHandle = nullptr;
    adc_cali_curve_fitting_config_t caliCfg = {};
    caliCfg.unit_id = unit;
    caliCfg.chan = channel;
    caliCfg.atten = ADC_ATTEN_DB_12;
    caliCfg.bitwidth = ADC_BITWIDTH_DEFAULT;
    if (adc_cali_create_scheme_curve_fitting(&caliCfg, &caliHandle) != ESP_OK)
        LOG_W(MODULE_PREFIX, "begin ADC calibration unavailable - readings are approximate");
    _adcHandle = adcHandle;
    _adcCali = caliHandle;
    _adcChannel = channel;

    // Emitter PWM (for pulses at less than full brightness)
    if (_irEnable)
        _pwmReady = setupEmitterPwm();

    // Emitter pulse guard (a one-shot hardware timer per pulse; its interrupt runs even during flash writes)
    _guardUs = std::clamp<uint32_t>(config.getLong("guardUs", _maxPulseUs), _settleUs + 100, 5000);
    if (_irEnable)
    {
        gptimer_handle_t timer = nullptr;
        gptimer_config_t timerConfig = {};
        timerConfig.clk_src = GPTIMER_CLK_SRC_DEFAULT;
        timerConfig.direction = GPTIMER_COUNT_UP;
        timerConfig.resolution_hz = 1000000;
        gptimer_event_callbacks_t cbs = {};
        cbs.on_alarm = (gptimer_alarm_cb_t)guardISR;
        gptimer_alarm_config_t alarm = {};
        alarm.alarm_count = _guardUs;
        if ((gptimer_new_timer(&timerConfig, &timer) == ESP_OK) &&
                    (gptimer_register_event_callbacks(timer, &cbs, this) == ESP_OK) &&
                    (gptimer_set_alarm_action(timer, &alarm) == ESP_OK) &&
                    (gptimer_enable(timer) == ESP_OK))
        {
            _guardTimer = timer;
        }
        else
        {
            // Without the guard a stalled task could leave an emitter on: don't pulse them
            LOG_E(MODULE_PREFIX, "begin emitter guard timer failed - IR disabled");
            _irEnable = false;
        }
    }

    // Scan task
    _running = true;
    _lastCycleMs = millis();
    if (xTaskCreatePinnedToCore(taskEntry, "PanicButtonAnalog", 3072, this, _taskPriority, &_taskHandle, _taskCore) != pdPASS)
    {
        _running = false;
        LOG_E(MODULE_PREFIX, "begin task create failed");
        return false;
    }
    LOG_I(MODULE_PREFIX, "begin OK adcPin %d (unit %d ch %d) mux %d,%d,%d emitters %d,%d,%d irEnable %d scanMs %d settleUs %d "
                "samples %d core %d prio %d emitterDuty %d,%d,%d%% pwm %s %dHz",
                _adcPin, (int)unit, (int)channel, _muxPins[0], _muxPins[1], _muxPins[2],
                _emitterPins[0], _emitterPins[1], _emitterPins[2], _irEnable, (int)_scanMs.load(), (int)_settleUs,
                (int)_samplesPerRead, _taskCore, _taskPriority, _emitterDutyPct[0].load(), _emitterDutyPct[1].load(),
                _emitterDutyPct[2].load(), _pwmReady ? "ready" : "none", (int)_emitterPwmHz);
    return true;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Set up the LEDC timer and a channel per emitter. The channels are left stopped and the pins are put back
///        to plain GPIO outputs (low): a pulse at less than full duty connects its pin to the channel for the pulse
bool PanicButtonAnalog::setupEmitterPwm()
{
    // Resolution: the most bits the source clock allows at this frequency (200 kHz: 8 bits)
    uint32_t div = LEDC_SRC_CLK_HZ / _emitterPwmHz;
    uint32_t bits = 1;
    while ((bits < 14) && ((1u << (bits + 1)) <= div))
        bits++;
    _pwmResBits = bits;

    ledc_timer_config_t timerCfg = {};
    timerCfg.speed_mode = EMITTER_PWM_MODE;
    timerCfg.timer_num = EMITTER_PWM_TIMER;
    timerCfg.duty_resolution = (ledc_timer_bit_t)bits;
    timerCfg.freq_hz = _emitterPwmHz;
    timerCfg.clk_cfg = LEDC_AUTO_CLK;
    esp_err_t err = ledc_timer_config(&timerCfg);
    if (err != ESP_OK)
    {
        LOG_W(MODULE_PREFIX, "setupEmitterPwm timer %dHz %d bits failed (%d) - emitters at full brightness only",
                    (int)_emitterPwmHz, (int)bits, (int)err);
        return false;
    }
    for (uint32_t i = 0; i < NUM_IR; i++)
    {
        if (_emitterPins[i] < 0)
            continue;
        ledc_channel_config_t chanCfg = {};
        chanCfg.gpio_num = _emitterPins[i];
        chanCfg.speed_mode = EMITTER_PWM_MODE;
        chanCfg.channel = (ledc_channel_t)(EMITTER_PWM_FIRST_CHANNEL + i);
        chanCfg.intr_type = LEDC_INTR_DISABLE;
        chanCfg.timer_sel = EMITTER_PWM_TIMER;
        chanCfg.duty = 0;
        chanCfg.hpoint = 0;
        err = ledc_channel_config(&chanCfg);
        if (err != ESP_OK)
        {
            LOG_W(MODULE_PREFIX, "setupEmitterPwm IR%d channel failed (%d) - emitters at full brightness only", (int)i + 1, (int)err);
            for (uint32_t j = 0; j < NUM_IR; j++)
                pinToGpioLow(_emitterPins[j]);
            return false;
        }
        ledc_stop(EMITTER_PWM_MODE, chanCfg.channel, 0);
        pinToGpioLow(_emitterPins[i]);
    }
    return true;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Set an emitter's duty while pulsed
bool PanicButtonAnalog::setEmitterDuty(uint8_t ir, uint8_t dutyPct)
{
    if (ir >= NUM_IR)
        return false;
    dutyPct = std::clamp<uint8_t>(dutyPct, 1, 100);
    if ((dutyPct < 100) && !_pwmReady)
        return false;
    _emitterDutyPct[ir] = dutyPct;
    LOG_I(MODULE_PREFIX, "setEmitterDuty IR%d %d%%", ir + 1, dutyPct);
    return true;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief A pin as a plain GPIO output, low (whatever it was connected to before)
void PanicButtonAnalog::pinToGpioLow(int pin)
{
    if (pin < 0)
        return;
    esp_rom_gpio_connect_out_signal(pin, SIG_GPIO_OUT_IDX, false, false);
    gpio_set_level((gpio_num_t)pin, 0);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Emitter on: a plain high at 100 % duty, otherwise its LEDC channel connected to the pin and started
void PanicButtonAnalog::emitterOn(uint8_t ir)
{
    int pin = _emitterPins[ir];
    if (pin < 0)
        return;
    uint8_t duty = _emitterDutyPct[ir].load();
    if ((duty >= 100) || !_pwmReady)
    {
        gpio_set_level((gpio_num_t)pin, 1);
        return;
    }
    ledc_channel_t channel = (ledc_channel_t)(EMITTER_PWM_FIRST_CHANNEL + ir);
    uint32_t dutyVal = ((uint32_t)duty * (1u << _pwmResBits) + 50) / 100;
    if (dutyVal == 0)
        dutyVal = 1;
    esp_rom_gpio_connect_out_signal(pin, LEDC_LS_SIG_OUT0_IDX + channel, false, false);
    ledc_set_duty(EMITTER_PWM_MODE, channel, dutyVal);
    ledc_update_duty(EMITTER_PWM_MODE, channel);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Emitter off, and its pin back to a plain low GPIO output
void PanicButtonAnalog::emitterOff(uint8_t ir)
{
    int pin = _emitterPins[ir];
    if (pin < 0)
        return;
    if (_pwmReady)
        ledc_stop(EMITTER_PWM_MODE, (ledc_channel_t)(EMITTER_PWM_FIRST_CHANNEL + ir), 0);
    pinToGpioLow(pin);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Watchdog (main loop): emitters forced off if the scan task has stopped completing cycles
void PanicButtonAnalog::loop()
{
    if (!_running.load())
        return;
    bool stalled = Raft::isTimeout(millis(), _lastCycleMs.load(), std::max<uint32_t>(_scanMs.load() * 10, 500));
    if (stalled && !_watchdogTripped)
    {
        allEmittersOff();
        _emittersForcedOff++;
        LOG_E(MODULE_PREFIX, "loop scan task stalled - emitters forced off");
    }
    _watchdogTripped = stalled;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Copy the latest results
bool PanicButtonAnalog::getSnapshot(Snapshot& snapshot) const
{
    taskENTER_CRITICAL(&_snapLock);
    snapshot = _snapshot;
    taskEXIT_CRITICAL(&_snapLock);
    return snapshot.cycles > 0;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Latest reading of a channel (mV)
int PanicButtonAnalog::getChannelMv(uint8_t channel, bool& isValid, uint32_t maxAgeMs) const
{
    isValid = false;
    if (channel >= NUM_CHANNELS)
        return 0;
    taskENTER_CRITICAL(&_snapLock);
    uint16_t mv = _snapshot.mv[channel];
    uint32_t timeMs = _snapshot.chanTimeMs[channel];
    taskEXIT_CRITICAL(&_snapLock);
    isValid = (timeMs != 0) && ((maxAgeMs == 0) || !Raft::isTimeout(millis(), timeMs, maxAgeMs));
    return mv;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Debug JSON (no braces)
String PanicButtonAnalog::getDebugJSON() const
{
    Snapshot snap;
    getSnapshot(snap);
    String mvStr;
    for (uint8_t i = 0; i < NUM_CHANNELS; i++)
        mvStr += (i ? "," : "") + String(snap.mv[i]);
    char buf[480];
    snprintf(buf, sizeof(buf), R"("run":%d,"cycles":%u,"maxCycleUs":%u,"irEn":%d,"irCh":%d,"pulseMaxUs":%u,"longPulses":%u,)"
                R"("emOffForced":%u,"guardUs":%u,"guardTrips":%u,"stalledPulseUs":%u,"irDark":[%u,%u,%u],"irLit":[%u,%u,%u],"near":%u,)"
                R"("emDuty":[%u,%u,%u],"mv":[)",
                _running.load(), (unsigned)snap.cycles, (unsigned)_maxCycleUs, _irEnable,
                (_irChanEnable[0] ? 1 : 0) | (_irChanEnable[1] ? 2 : 0) | (_irChanEnable[2] ? 4 : 0), (unsigned)_longestPulseUs,
                (unsigned)_longPulses, (unsigned)_emittersForcedOff, (unsigned)_guardUs, (unsigned)_guardTrips,
                (unsigned)_longestStalledUs, snap.irDarkMv[0], snap.irDarkMv[1], snap.irDarkMv[2],
                snap.irLitMv[0], snap.irLitMv[1], snap.irLitMv[2], snap.irNear,
                _emitterDutyPct[0].load(), _emitterDutyPct[1].load(), _emitterDutyPct[2].load());
    return String(buf) + mvStr + "]";
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Scan task
void PanicButtonAnalog::taskEntry(void* pArg)
{
    PanicButtonAnalog* pThis = static_cast<PanicButtonAnalog*>(pArg);
    TickType_t lastWake = xTaskGetTickCount();
    while (true)
    {
        pThis->scanCycle();
        vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(pThis->_scanMs.load()));
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief One scan cycle: ambient; each IR channel dark then lit (if enabled); one slow channel in rotation
void PanicButtonAnalog::scanCycle()
{
    uint64_t startUs = esp_timer_get_time();
    uint32_t nowMs = millis();
    uint16_t mv[NUM_CHANNELS];
    bool read[NUM_CHANNELS] = {};
    uint16_t irDark[NUM_IR] = {}, irLit[NUM_IR] = {};
    uint8_t irNear = 0;

    // Ambient light
    mv[CH_AMBIENT] = readChannelMv(CH_AMBIENT);
    read[CH_AMBIENT] = true;

    // IR: background with the emitter off, then lit. Each emitter is on for one settle time and one reading
    static const uint8_t IR_CHANNELS[NUM_IR] = {CH_IR1, CH_IR2, CH_IR3};
    if (_irEnable)
    {
        for (uint8_t i = 0; i < NUM_IR; i++)
        {
            if (!_irChanEnable[i])
                continue;       // off: never read, emitter never pulsed (dark and lit stay 0)
            irDark[i] = readChannelMv(IR_CHANNELS[i]);

            // Emitter on for one settle time and one reading. The task runs at a high priority meanwhile so that
            // other tasks can't stretch the pulse (only the radio controller and IPC tasks are higher)
            vTaskPrioritySet(nullptr, _emitterPriority);
            gptimer_handle_t guard = (gptimer_handle_t)_guardTimer;
            uint32_t tripsBefore = _guardTrips;
            gptimer_set_raw_count(guard, 0);
            gptimer_start(guard);
            uint64_t onUs = esp_timer_get_time();
            emitterOn(i);
            esp_rom_delay_us(_settleUs);
            irLit[i] = readMv();
            if ((i < 2) && (_irDigitalPins[i] >= 0) && (gpio_get_level((gpio_num_t)_irDigitalPins[i]) == 0))
                irNear |= (1 << i);     // the Schmitt inverter output is low when the receiver sees light
            emitterOff(i);
            uint32_t pulseUs = (uint32_t)(esp_timer_get_time() - onUs);
            gptimer_stop(guard);
            vTaskPrioritySet(nullptr, _taskPriority);

            // The guard switched the emitter off before the reading was taken: the reading isn't a lit one, so keep
            // the previous one
            bool guardTripped = (_guardTrips != tripsBefore);
            if (guardTripped)
            {
                _guardReadingsDropped++;
                taskENTER_CRITICAL(&_snapLock);
                irLit[i] = _snapshot.irLitMv[i];
                irDark[i] = _snapshot.irDarkMv[i];
                taskEXIT_CRITICAL(&_snapLock);
            }
            // Pulse length: the time the task held the emitter on, unless the guard cut it short (the task was stalled,
            // e.g. by a flash write)
            uint32_t emitterOnUs = guardTripped ? std::min(pulseUs, _guardUs) : pulseUs;
            if (guardTripped)
                _longestStalledUs = std::max(_longestStalledUs, pulseUs);
            if (emitterOnUs > _longestPulseUs)
                _longestPulseUs = emitterOnUs;
            if (emitterOnUs > _maxPulseUs)
            {
                _longPulses++;
                LOG_W(MODULE_PREFIX, "scanCycle IR%d emitter pulse %dus (limit %dus)", i + 1, (int)emitterOnUs, (int)_maxPulseUs);
            }
            mv[IR_CHANNELS[i]] = irLit[i];
            read[IR_CHANNELS[i]] = true;
        }
    }

    // One slow channel per cycle
    static const uint8_t SLOW_CHANNELS[] = {CH_USB, CH_BUTTON, CH_VERSION};
    uint8_t slowChan = SLOW_CHANNELS[_slowChanIdx];
    _slowChanIdx = (_slowChanIdx + 1) % sizeof(SLOW_CHANNELS);
    mv[slowChan] = readChannelMv(slowChan);
    read[slowChan] = true;

    // Publish
    taskENTER_CRITICAL(&_snapLock);
    for (uint8_t c = 0; c < NUM_CHANNELS; c++)
    {
        if (!read[c])
            continue;
        _snapshot.mv[c] = mv[c];
        _snapshot.chanTimeMs[c] = nowMs ? nowMs : 1;
    }
    if (_irEnable)
    {
        for (uint8_t i = 0; i < NUM_IR; i++)
        {
            _snapshot.irDarkMv[i] = irDark[i];
            _snapshot.irLitMv[i] = irLit[i];
        }
        _snapshot.irNear = irNear;
        _snapshot.irCycles++;
    }
    _snapshot.cycles++;
    _snapshot.timeMs = nowMs;
    taskEXIT_CRITICAL(&_snapLock);
    _lastCycleMs = millis();
    uint32_t cycleUs = (uint32_t)(esp_timer_get_time() - startUs);
    if (cycleUs > _maxCycleUs)
        _maxCycleUs = cycleUs;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Select a multiplexer channel (S0 = bit 0)
void PanicButtonAnalog::selectChannel(uint8_t channel)
{
    for (int bit = 0; bit < 3; bit++)
        if (_muxPins[bit] >= 0)
            gpio_set_level((gpio_num_t)_muxPins[bit], (channel >> bit) & 1);
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Select a channel, let it settle, read it (mV)
int PanicButtonAnalog::readChannelMv(uint8_t channel)
{
    selectChannel(channel);
    esp_rom_delay_us(_settleUs);
    return readMv();
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Read the ADC (mean of the configured number of samples), in mV
int PanicButtonAnalog::readMv()
{
    if (!_adcHandle)
        return 0;
    int32_t sum = 0;
    uint32_t n = 0;
    for (uint32_t i = 0; i < _samplesPerRead; i++)
    {
        int raw = 0;
        if (adc_oneshot_read((adc_oneshot_unit_handle_t)_adcHandle, (adc_channel_t)_adcChannel, &raw) != ESP_OK)
            continue;
        int mv = raw;
        if (_adcCali)
            adc_cali_raw_to_voltage((adc_cali_handle_t)_adcCali, raw, &mv);
        sum += mv;
        n++;
    }
    return n ? std::clamp<int>(sum / (int32_t)n, 0, 65535) : 0;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Emitter pulse guard: the pulse has run to guardUs, so every emitter off now. Runs from IRAM with the
///        cache disabled too (CONFIG_GPTIMER_ISR_CACHE_SAFE), so only register writes, ROM code and DRAM data here.
///        A pin pulsing from its LEDC channel is first connected back to the GPIO output (a GPIO matrix write, in
///        ROM), or the level would have no effect
IRAM_ATTR bool PanicButtonAnalog::guardISR(void* pTimer, const void* pEvent, void* pArg)
{
    PanicButtonAnalog* pThis = static_cast<PanicButtonAnalog*>(pArg);
    for (uint32_t i = 0; i < NUM_IR; i++)
    {
        int pin = pThis->_emitterPins[i];
        if (pin < 0)
            continue;
        esp_rom_gpio_connect_out_signal(pin, SIG_GPIO_OUT_IDX, false, false);
        gpio_ll_set_level(&GPIO, pin, 0);
    }
    pThis->_guardTrips = pThis->_guardTrips + 1;
    return false;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @brief Every emitter off (and every pin a plain low GPIO output)
void PanicButtonAnalog::allEmittersOff()
{
    for (uint8_t i = 0; i < NUM_IR; i++)
        emitterOff(i);
}
