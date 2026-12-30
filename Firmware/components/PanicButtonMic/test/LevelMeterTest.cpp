// Host test for LevelMeter (run_tests.sh)
#include "LevelMeter.h"
#include <math.h>
#include <stdio.h>
#include <vector>
using panicbuttonmic::LevelMeter;

static int failed = 0;
static void near(const char* what, float got, float want, float tol)
{
    bool ok = fabsf(got - want) <= tol;
    printf("%s %s: %.2f (expected %.2f)\n", ok ? "ok  " : "FAIL", what, got, want);
    failed += ok ? 0 : 1;
}

static std::vector<int16_t> sine(float amp, float hz, float secs, float dc = 0)
{
    std::vector<int16_t> v((size_t)(secs * 16000));
    for (size_t i = 0; i < v.size(); i++)
    {
        float s = (dc + amp * sinf(2 * (float)M_PI * hz * i / 16000)) * 32768;
        v[i] = (int16_t)fmaxf(-32768, fminf(32767, s));
    }
    return v;
}

int main()
{
    LevelMeter m;
    m.init(16000, 250, 0);
    auto s = sine(0.5f, 1000, 2);
    m.process(s.data(), s.size());
    near("half-scale sine rms", m.report().rmsDb, -9.03f, 0.1f);
    near("half-scale sine level", m.report().levelDb, -9.03f, 0.1f);
    near("half-scale sine peak", m.report().peakDb, -6.02f, 0.1f);
    near("reports in 1.9 s", m.report().seq, 7, 0);
    near("no clipping", m.report().clipped, 0, 0);

    m.init(16000, 250, 131);
    s = sine(0.01f, 1000, 2, 0.25f);
    m.process(s.data(), s.size());
    near("DC removed, calibrated", m.report().rmsDb, 131 - 43.01f, 0.2f);

    m.clear();
    s = sine(1.5f, 200, 1);
    m.process(s.data(), s.size());
    near("clipping counted", m.report().clipped > 0, 1, 0);

    m.init(16000, 250, 0);
    std::vector<int16_t> quiet(16000, 0);
    m.process(quiet.data(), quiet.size());
    near("silence", m.report().rmsDb, LevelMeter::FLOOR_DB, 0);

    // The level falls with the 125 ms time constant: e^-2 (-8.7 dB) after 250 ms of silence
    m.init(16000, 10, 0);
    s = sine(0.5f, 1000, 2);
    m.process(s.data(), s.size());
    m.process(quiet.data(), 4000);
    near("decay over 250 ms", m.report().levelDb, -9.03f - 8.69f, 0.4f);

    printf("%s\n", failed ? "FAILED" : "PASSED");
    return failed ? 1 : 0;
}
