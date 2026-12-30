////////////////////////////////////////////////////////////////////////////////
//
// PanicButtonAnalog.h
//
// The PanicButton's analog front end: one ADC input (GPIO4) behind a 74HC4051 8-way
// multiplexer (select GPIO5/6/7), and the three IR emitters. This is the only
// code that touches the multiplexer, the ADC channel and the emitter pins. It
// scans on its own task (so the settle delays never block the main loop) and
// keeps the results in a snapshot that devices read: PanicButtonPower (USB present,
// button level, board version) and, later, PanicButtonLight (IR and ambient).
//
// Emitter duty: an emitter can be pulsed at less than full brightness, as a
// 200 kHz PWM (LEDC) that the receiver's phototransistor averages (its rise time
// is about 15 us). That brings a receiver out of saturation when its target
// reflects too much, as the thumb button's white disc does for IR3 on v0.1.
//
// Channels can be switched off (irChannels in the analog config): a channel
// that is off is never read and its emitter never pulsed. The Panic Button
// enclosure covers IR1 and IR2 (the finger sensors on the underside), so only
// IR3, the plunger's sensor, is on in that SysType.
//
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <stdint.h>
#include <atomic>
#include <algorithm>
#include "RaftArduino.h"
#include "RaftJsonIF.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

class PanicButtonAnalog
{
public:
    // Multiplexer channels (v0.1 netlist)
    static constexpr uint8_t CH_BUTTON = 0;     // power button level (1M/1M divider)
    static constexpr uint8_t CH_IR1 = 1;        // IR1 receiver (underside, left rear)
    static constexpr uint8_t CH_IR2 = 2;        // IR2 receiver (underside, right rear)
    static constexpr uint8_t CH_AMBIENT = 3;    // ambient light (ALS-PT19)
    static constexpr uint8_t CH_UNUSED = 4;
    static constexpr uint8_t CH_IR3 = 5;        // IR3 receiver (top, centre)
    static constexpr uint8_t CH_USB = 6;        // USB present (1M/1M divider from USB 5 V)
    static constexpr uint8_t CH_VERSION = 7;    // board version divider
    static constexpr uint8_t NUM_CHANNELS = 8;
    static constexpr uint8_t NUM_IR = 3;

    // Results of the scan
    struct Snapshot
    {
        uint32_t cycles = 0;                    // scan cycles completed (0 = no results yet)
        uint32_t timeMs = 0;                    // when the last cycle completed
        uint16_t mv[NUM_CHANNELS] = {};         // latest reading of each channel (mV); IR channels: lit
        uint32_t chanTimeMs[NUM_CHANNELS] = {}; // when each channel was last read (0 = never)
        uint16_t irDarkMv[NUM_IR] = {};         // IR receiver with its emitter off
        uint16_t irLitMv[NUM_IR] = {};          // IR receiver with its emitter on
        uint8_t irNear = 0;                     // digital IR (Schmitt) while lit: bit 0 = IR1, bit 1 = IR2
        uint32_t irCycles = 0;                  // cycles that read the IR channels
    };

    // The one scanner
    static PanicButtonAnalog& instance();

    /// @brief Configure and start the scan task (once; later calls do nothing)
    /// @param config the "analog" settings (see begin() in the .cpp for the keys and defaults)
    /// @return true if running
    bool begin(const RaftJsonIF& config);

    /// @brief Watchdog, called from the main loop: if the scan task has stopped, force every emitter off
    void loop();

    /// @brief Copy the latest results
    /// @return false if there are no results yet
    bool getSnapshot(Snapshot& snapshot) const;

    /// @brief Latest reading of a channel (mV)
    /// @param maxAgeMs readings older than this are not valid (0 = any age)
    int getChannelMv(uint8_t channel, bool& isValid, uint32_t maxAgeMs = 0) const;

    /// @brief Whether the scan task is running
    bool isRunning() const { return _running.load(); }

    /// @brief Set an emitter's brightness while it is pulsed (PWM duty, 1-100 %; 100 is a plain full pulse). Takes
    ///        effect from the next scan cycle; not saved (the analog config's emitterDutyPct sets the start value)
    /// @param ir 0-2 for IR1-IR3
    /// @return false if the channel is invalid or PWM isn't available
    bool setEmitterDuty(uint8_t ir, uint8_t dutyPct);

    /// @brief An emitter's brightness while pulsed (%)
    uint8_t getEmitterDuty(uint8_t ir) const { return ir < NUM_IR ? _emitterDutyPct[ir].load() : 0; }

    /// @brief Whether an IR channel is scanned (irChannels in the config; a channel that is off reads 0 and its
    ///        emitter is never pulsed)
    /// @param ir 0-2 for IR1-IR3
    bool isIrEnabled(uint8_t ir) const { return (ir < NUM_IR) && _irEnable && _irChanEnable[ir]; }

    /// @brief The scan period (ms): slower in standby (PanicButtonPower), when a press only needs catching. Takes effect
    ///        from the next cycle; not saved (the analog config's scanMs sets the start value)
    void setScanMs(uint32_t ms) { _scanMs = std::clamp<uint32_t>(ms, 5, 1000); }
    uint32_t getScanMs() const { return _scanMs.load(); }

    /// @brief Debug JSON (no braces)
    String getDebugJSON() const;

private:
    PanicButtonAnalog() = default;

    // Config
    int _adcPin = 4;
    int _muxPins[3] = {5, 6, 7};
    int _emitterPins[NUM_IR] = {21, 47, 48};
    int _irDigitalPins[2] = {38, 39};
    std::atomic<uint32_t> _scanMs{20};
    uint32_t _settleUs = 200;
    uint32_t _samplesPerRead = 4;
    bool _irEnable = false;
    bool _irChanEnable[NUM_IR] = {true, true, true};
    int _taskCore = 0;
    int _taskPriority = 3;
    int _emitterPriority = 22;          // task priority while an emitter is on, so the pulse isn't stretched
    uint32_t _maxPulseUs = 2000;        // a pulse longer than this is counted (and logged)

    // Emitter PWM (LEDC): each emitter's duty while pulsed. Below 100 the pin is switched to its LEDC channel for the
    // pulse and back to a plain low GPIO output after it (so the guard interrupt and the watchdog, which drive the
    // pins as GPIOs, always work)
    std::atomic<uint8_t> _emitterDutyPct[NUM_IR] = {100, 100, 100};
    uint32_t _emitterPwmHz = 200000;
    uint32_t _pwmResBits = 8;
    bool _pwmReady = false;
    bool setupEmitterPwm();
    void emitterOn(uint8_t ir);
    void emitterOff(uint8_t ir);
    void pinToGpioLow(int pin);

    // ADC (handles are opaque in esp_adc)
    void* _adcHandle = nullptr;
    void* _adcCali = nullptr;
    int _adcChannel = -1;

    // Task and results
    TaskHandle_t _taskHandle = nullptr;
    std::atomic<bool> _running{false};
    std::atomic<uint32_t> _lastCycleMs{0};
    mutable portMUX_TYPE _snapLock = portMUX_INITIALIZER_UNLOCKED;
    Snapshot _snapshot;
    uint8_t _slowChanIdx = 0;
    uint32_t _maxCycleUs = 0;
    uint32_t _longestPulseUs = 0;
    uint32_t _longPulses = 0;
    uint32_t _emittersForcedOff = 0;

    // Emitter pulse guard: a hardware timer armed for each pulse whose interrupt (cache-safe, so it runs even while
    // flash is being written and every task is stalled) switches the emitters off at guardUs. A flash write
    // otherwise stretched a pulse to 13 ms
    void* _guardTimer = nullptr;
    uint32_t _guardUs = 2000;
    volatile uint32_t _guardTrips = 0;
    uint32_t _guardReadingsDropped = 0;
    uint32_t _longestStalledUs = 0;     // longest stall during a pulse that the guard cut short
    static bool guardISR(void* pTimer, const void* pEvent, void* pArg);
    bool _watchdogTripped = false;

    // Scanning
    static void taskEntry(void* pArg);
    void scanCycle();
    void selectChannel(uint8_t channel);
    int readMv();
    int readChannelMv(uint8_t channel);
    void allEmittersOff();

    static constexpr const char* MODULE_PREFIX = "PanicButtonAnalog";
};
