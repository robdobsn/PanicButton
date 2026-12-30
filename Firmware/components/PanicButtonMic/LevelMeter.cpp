////////////////////////////////////////////////////////////////////////////////
//
// LevelMeter.cpp - see LevelMeter.h
//
////////////////////////////////////////////////////////////////////////////////

#include "LevelMeter.h"
#include <math.h>

namespace panicbuttonmic {

static constexpr float LEVEL_TIME_S = 0.125f;
static constexpr float DC_CORNER_HZ = 20.0f;
static constexpr uint32_t SETTLE_MS = 100;

void LevelMeter::init(uint32_t sampleRateHz, uint32_t reportIntervalMs, float calOffsetDb)
{
    _sampleRateHz = sampleRateHz ? sampleRateHz : 16000;
    _settleSamples = _sampleRateHz * SETTLE_MS / 1000;
    _levelCoef = 1.0f - expf(-1.0f / (LEVEL_TIME_S * _sampleRateHz));
    _dcCoef = 1.0f - expf(-2.0f * (float)M_PI * DC_CORNER_HZ / _sampleRateHz);
    _calOffsetDb = calOffsetDb;
    setReportIntervalMs(reportIntervalMs);
    clear();
}

void LevelMeter::setReportIntervalMs(uint32_t ms)
{
    uint32_t samples = (uint32_t)((uint64_t)_sampleRateHz * ms / 1000);
    _samplesPerReport = samples ? samples : 1;
}

void LevelMeter::clear()
{
    _dcEstimate = 0;
    _settleLeft = _settleSamples;
    _levelPow = 0;
    _sumSq = 0;
    _peak = 0;
    _count = 0;
    _clipped = 0;
    uint32_t seq = _report.seq;
    _report = Report();
    _report.seq = seq;
}

float LevelMeter::toDb(float meanSquare) const
{
    float db = meanSquare > 0 ? 10.0f * log10f(meanSquare) : FLOOR_DB;
    return (db < FLOOR_DB ? FLOOR_DB : db) + _calOffsetDb;
}

bool LevelMeter::process(const int16_t* pSamples, uint32_t numSamples)
{
    bool ready = false;
    for (uint32_t i = 0; i < numSamples; i++)
    {
        float x = pSamples[i] / 32768.0f;
        _dcEstimate += _dcCoef * (x - _dcEstimate);
        if (_settleLeft)
        {
            _settleLeft--;
            continue;
        }
        float ac = x - _dcEstimate;
        float sq = ac * ac;
        _levelPow += _levelCoef * (sq - _levelPow);
        _sumSq += sq;
        if (fabsf(ac) > _peak)
            _peak = fabsf(ac);
        if ((pSamples[i] == INT16_MAX) || (pSamples[i] == INT16_MIN))
            _clipped++;
        if (++_count < _samplesPerReport)
            continue;
        _report.levelDb = toDb(_levelPow);
        _report.rmsDb = toDb(_sumSq / _count);
        _report.peakDb = toDb(_peak * _peak);
        _report.clipped = _clipped;
        _report.seq++;
        _sumSq = 0;
        _peak = 0;
        _count = 0;
        _clipped = 0;
        ready = true;
    }
    return ready;
}

} // namespace panicbuttonmic
