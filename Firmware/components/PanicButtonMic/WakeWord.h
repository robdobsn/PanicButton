/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// WakeWord: the "Lucy Panic" detector (plan §6.6)
//
// A small keyword-spotting network trained on synthetic speech (devdocs/tools/kws: Piper and Polly voices,
// train.py) and exported as a .kws file that this class loads from LittleFS; a retrained word is a file upload,
// not a reflash. Everything here is plain C++17 with no ESP-IDF dependency so the same arithmetic runs on a PC
// (test/WakeWordTest.cpp) against the Python reference (devdocs/tools/kws/features.py, train.py Streamer):
//
//   16 kHz PCM -> DC blocker -> 32 ms frames every 16 ms, Hann, 512-point FFT, power -> 40 mel bands, log
//   -> a 1.6 s window of frames, normalised (minus its maximum, floored, scaled to [-1, 0]: gain-free)
//   -> conv 3x3 /2, five depthwise-separable blocks, global average pool, one logit -> sigmoid
//   -> every strideHops frames a score (the shipped model: 12, 192 ms); the mean of the last `smooth` scores (2)
//      at or above the threshold is a detection, then nothing for the refractory time (2 s)
//
// Fed from PanicButtonMic's capture task with the mic's own blocks (feed() does the features; the inference runs
// on another task through setSynchronous(false) / inferenceDue() / runInference(), 80 ms on the ESP32-S3 for
// the shipped model, strides 2,1,2,1,1): no audio leaves this class, only the score and the detection count.
// Buffers come from the allocator given (PSRAM on the device: about 350 KB in all, mostly the three activation
// buffers for the default widths, laid out channel-last so the pointwise layers stream through PSRAM once).
//
// File format (little-endian; features.py and train.py export_kws are the reference):
//   "KWS1" u32 version=1, u32 sampleRate, frame, hop, numMel, numFrames; f32 logOffset, normRange, dcPole; u32 numBins
//   f32 threshold; u32 strideHops, smooth, refractoryMs
//   numMel x { u32 startBin, u32 count, f32 weight[count] }               (the mel filterbank)
//   u32 numLayers, then each:
//     1 conv2d:    u32 inC, outC, kh, kw, stride; f32 W[outC][inC][kh][kw], b[outC]            (ReLU after)
//     2 ds block:  u32 C, outC, kh, kw, stride; f32 Wdw[C][kh][kw], bdw[C], Wpw[outC][C], bpw[outC]   (ReLU after each)
//     3 global average pool
//     4 dense:     u32 in, out; f32 W[out][in], b[out]
//   Padding is kh/2, kw/2 ("same"); activations are channel-last, [time][mel][channel].
//
/////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <stddef.h>
#include <stdint.h>

namespace panicbuttonmic
{

class WakeWord
{
public:
    typedef void* (*AllocFn)(size_t size);
    typedef void (*FreeFn)(void* p);
    typedef void (*ScoreCB)(void* pArg, uint32_t frameIdx, float score);

    explicit WakeWord(AllocFn allocFn = nullptr, FreeFn freeFn = nullptr);   // nullptr: malloc / free
    ~WakeWord();

    // Load a model file's bytes (copied; false and *ppErr set when the file is not usable)
    bool load(const uint8_t* pData, size_t len, const char** ppErr = nullptr);
    void unload();
    bool isLoaded() const { return _loaded; }

    // Audio in: 16-bit PCM at the model's sample rate, any block size
    void feed(const int16_t* pSamples, size_t numSamples);
    // A microsecond clock, for timing the inferences (optional)
    typedef uint32_t (*ClockFn)();
    void setClock(ClockFn clock) { _clock = clock; }

    // Paused: features keep running (the window stays current) but nothing is inferred, and for holdoffFrames
    // after the pause ends neither (so the device's own clips, which the mic hears, never wake it)
    void setPaused(bool paused, uint32_t holdoffFrames = 32);
    bool isPaused() const { return _paused; }

    // Detections: true once per detection (or compare detections() between calls)
    bool takeDetection();

    // Running the model elsewhere: by default feed() runs it inline when a window is due (the PC test, the replay
    // test). With setSynchronous(false) feed() only marks the window due (inferenceDue()) and another task calls
    // runInference(), so the audio task never waits for the model; the ring of frames is then guarded by the lock
    // given, which both tasks take for a few microseconds
    typedef void (*LockFn)(void* pArg);
    void setLock(LockFn lock, LockFn unlock, void* pArg) { _lockFn = lock; _unlockFn = unlock; _lockArg = pArg; }
    void setSynchronous(bool sync) { _synchronous = sync; }
    bool inferenceDue() const { return _inferDue; }
    void runInference();

    // Sensitivity 0-100: 50 is the model file's threshold, 100 is 0.5, 0 is 0.98 (piecewise linear)
    void setSensitivity(uint8_t sens);
    float threshold() const { return _threshold; }

    // Readings
    float lastScore() const { return _lastScore; }
    uint32_t inferences() const { return _inferences; }
    uint32_t detections() const { return _detections; }
    uint32_t lastInferUs() const { return _lastInferUs; }
    uint32_t maxInferUs() const { return _maxInferUs; }
    uint32_t framesTotal() const { return _framesTotal; }
    size_t memoryBytes() const { return _memBytes; }
    uint32_t numWeights() const { return _numWeights; }
    void setScoreCallback(ScoreCB cb, void* pArg) { _scoreCB = cb; _scoreArg = pArg; }

    struct Params
    {
        uint32_t sampleRate = 0, frame = 0, hop = 0, numMel = 0, numFrames = 0, numBins = 0;
        uint32_t strideHops = 0, smooth = 0, refractoryMs = 0;
        float logOffset = 0, normRange = 0, dcPole = 0, fileThreshold = 0;
    };
    const Params& params() const { return _p; }

private:
    AllocFn _alloc;
    FreeFn _free;
    void* mem(size_t bytes);
    void release(void*& p);
    size_t _memBytes = 0;
    bool _loaded = false;
    Params _p;
    uint32_t _numWeights = 0;

    // The model file
    uint8_t* _pFile = nullptr;
    size_t _fileLen = 0;
    struct MelBand { uint32_t start, count; const float* pW; };
    MelBand* _pMel = nullptr;
    static constexpr uint32_t MAX_LAYERS = 16;
    struct Layer
    {
        uint32_t type = 0, inC = 0, outC = 0, kh = 0, kw = 0, stride = 1;
        const float* pW = nullptr; const float* pB = nullptr; const float* pW2 = nullptr; const float* pB2 = nullptr;
        uint32_t inH = 0, inW = 0, outH = 0, outW = 0;
    };
    Layer _layers[MAX_LAYERS];
    uint32_t _numLayers = 0;

    // Front end
    float _dcX = 0, _dcY = 0;
    float* _pHist = nullptr;            // the last `frame` DC-blocked samples, a ring
    uint32_t _histIdx = 0;
    uint64_t _samplesSeen = 0;
    float* _pWin = nullptr;
    float* _pRe = nullptr;
    float* _pIm = nullptr;
    float* _pTwCos = nullptr;
    float* _pTwSin = nullptr;
    uint16_t* _pBitRev = nullptr;
    float* _pPower = nullptr;
    float* _pMelRing = nullptr;         // [numFrames][numMel]
    uint32_t _frameIdx = 0;             // next ring slot
    uint32_t _framesTotal = 0;
    void frame();
    void fft();

    // Model
    float* _pAct[3] = {nullptr, nullptr, nullptr};
    size_t _actFloats = 0;
    ClockFn _clock = nullptr;
    volatile bool _inferDue = false;
    bool _synchronous = true;
    LockFn _lockFn = nullptr;
    LockFn _unlockFn = nullptr;
    void* _lockArg = nullptr;
    void lock() { if (_lockFn) _lockFn(_lockArg); }
    void unlock() { if (_unlockFn) _unlockFn(_lockArg); }
    static void conv2d(const Layer& L, const float* pIn, float* pOut);
    static void depthwise(const Layer& L, const float* pIn, float* pOut);
    static void pointwise(const Layer& L, const float* pIn, float* pOut);

    // Detection
    float _threshold = 0.85f;
    float* _pScores = nullptr;          // the last `smooth` scores
    uint32_t _scoreCount = 0;
    float _lastScore = 0;
    uint32_t _inferences = 0;
    uint32_t _detections = 0;
    uint32_t _lastInferUs = 0;
    uint32_t _maxInferUs = 0;
    int64_t _lastDetFrame = -1000000000LL;
    bool _detectionPending = false;
    bool _paused = false;
    uint32_t _holdoffUntilFrame = 0;
    ScoreCB _scoreCB = nullptr;
    void* _scoreArg = nullptr;
};

}
