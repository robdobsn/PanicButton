////////////////////////////////////////////////////////////////////////////////
//
// LevelMeter.h
//
// A simple sound level meter for 16-bit mono samples: a smoothed level (125 ms
// time constant, not frequency weighted), and the RMS, peak and clipped sample
// count of each report interval. Portable C++, tested on the host
// (test/LevelMeterTest.cpp).
//
// PRIVACY: no audio is kept. Each sample is folded into running sums and
// forgotten; the only sample-like state is the DC filter's, wiped by clear().
//
// Not thread safe: one task calls process() and report().
//
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <stdint.h>

namespace panicbuttonmic {

class LevelMeter
{
public:
    static constexpr float FLOOR_DB = -120.0f;  // silence, before the calibration offset

    struct Report
    {
        float levelDb = FLOOR_DB;               // smoothed level
        float rmsDb = FLOOR_DB;                 // over the report interval
        float peakDb = FLOOR_DB;                // highest sample in the interval
        uint32_t clipped = 0;                   // samples at full scale in the interval
        uint32_t seq = 0;                       // one more for each report
    };

    void init(uint32_t sampleRateHz, uint32_t reportIntervalMs, float calOffsetDb);
    void setReportIntervalMs(uint32_t ms);
    void setCalOffsetDb(float db) { _calOffsetDb = db; }

    // Forget the audio seen so far (capture starting or stopping)
    void clear();

    // Take samples; true if a new report is ready
    bool process(const int16_t* pSamples, uint32_t numSamples);
    const Report& report() const { return _report; }

private:
    float toDb(float meanSquare) const;

    uint32_t _sampleRateHz = 16000;
    uint32_t _samplesPerReport = 4000;
    uint32_t _settleSamples = 1600;             // ignored after clear() while the mic starts
    float _calOffsetDb = 0;
    float _levelCoef = 0;
    float _dcCoef = 0;
    float _dcEstimate = 0;
    uint32_t _settleLeft = 1600;
    float _levelPow = 0;
    float _sumSq = 0;
    float _peak = 0;
    uint32_t _count = 0;
    uint32_t _clipped = 0;
    Report _report;
};

} // namespace panicbuttonmic
