/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// WakeWord: the "Lucy Panic" detector - see WakeWord.h
//
/////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Speed over size for this file (the component's -Os would cost a third): a million multiply-adds every window
#pragma GCC optimize ("O2")
#include "WakeWord.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace panicbuttonmic
{

static const float PI_F = 3.14159265358979f;

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Memory

WakeWord::WakeWord(AllocFn allocFn, FreeFn freeFn)
    : _alloc(allocFn ? allocFn : (AllocFn)malloc), _free(freeFn ? freeFn : (FreeFn)free)
{
}

WakeWord::~WakeWord()
{
    unload();
}

void* WakeWord::mem(size_t bytes)
{
    void* p = _alloc(bytes);
    if (p)
    {
        memset(p, 0, bytes);
        _memBytes += bytes;
    }
    return p;
}

void WakeWord::release(void*& p)
{
    if (p)
        _free(p);
    p = nullptr;
}

void WakeWord::unload()
{
    _loaded = false;
    void* ptrs[] = {_pFile, _pMel, _pHist, _pWin, _pRe, _pIm, _pTwCos, _pTwSin, _pBitRev, _pPower, _pMelRing,
                    _pAct[0], _pAct[1], _pAct[2], _pScores};
    for (void*& p : ptrs)
        release(p);
    _pFile = nullptr; _pMel = nullptr; _pHist = nullptr; _pWin = nullptr; _pRe = nullptr; _pIm = nullptr;
    _pTwCos = nullptr; _pTwSin = nullptr; _pBitRev = nullptr; _pPower = nullptr; _pMelRing = nullptr;
    _pAct[0] = _pAct[1] = _pAct[2] = nullptr; _pScores = nullptr;
    _memBytes = 0;
    _numLayers = 0;
    _numWeights = 0;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Loading

namespace
{
struct Reader
{
    const uint8_t* p;
    size_t len;
    size_t pos = 0;
    bool ok = true;
    uint32_t u32()
    {
        if (pos + 4 > len) { ok = false; return 0; }
        uint32_t v = (uint32_t)p[pos] | ((uint32_t)p[pos + 1] << 8) | ((uint32_t)p[pos + 2] << 16) | ((uint32_t)p[pos + 3] << 24);
        pos += 4;
        return v;
    }
    float f32()
    {
        uint32_t v = u32();
        float f;
        memcpy(&f, &v, 4);
        return f;
    }
    const float* floats(size_t n)
    {
        if (pos + 4 * n > len) { ok = false; return nullptr; }
        const float* f = (const float*)(p + pos);
        pos += 4 * n;
        return f;
    }
};
}

bool WakeWord::load(const uint8_t* pData, size_t len, const char** ppErr)
{
    const char* err = nullptr;
    unload();
    if (!pData || (len < 64) || (memcmp(pData, "KWS1", 4) != 0))
        err = "not a KWS1 file";
    if (!err)
    {
        // Copied so the weights stay 4-byte aligned and live where the allocator puts them
        _pFile = (uint8_t*)mem(len);
        if (!_pFile)
            err = "no memory for the model file";
    }
    Reader r{pData, len};
    if (!err)
    {
        memcpy(_pFile, pData, len);
        _fileLen = len;
        r = Reader{_pFile, len};
        r.pos = 4;
        uint32_t version = r.u32();
        _p.sampleRate = r.u32(); _p.frame = r.u32(); _p.hop = r.u32(); _p.numMel = r.u32(); _p.numFrames = r.u32();
        _p.logOffset = r.f32(); _p.normRange = r.f32(); _p.dcPole = r.f32(); _p.numBins = r.u32();
        _p.fileThreshold = r.f32(); _p.strideHops = r.u32(); _p.smooth = r.u32(); _p.refractoryMs = r.u32();
        if (!r.ok || (version != 1))
            err = "bad header";
        else if ((_p.frame < 64) || (_p.frame > 2048) || (_p.frame & (_p.frame - 1)) || (_p.hop == 0) || (_p.hop > _p.frame) ||
                 (_p.numBins != _p.frame / 2 + 1) || (_p.numMel == 0) || (_p.numMel > 128) || (_p.numFrames == 0) ||
                 (_p.numFrames > 400) || (_p.strideHops == 0) || (_p.smooth == 0) || (_p.smooth > 32))
            err = "header values out of range";
    }
    if (!err)
    {
        _pMel = (MelBand*)mem(sizeof(MelBand) * _p.numMel);
        if (!_pMel)
            err = "no memory";
        for (uint32_t m = 0; !err && (m < _p.numMel); m++)
        {
            _pMel[m].start = r.u32();
            _pMel[m].count = r.u32();
            _pMel[m].pW = r.floats(_pMel[m].count);
            if (!r.ok || (_pMel[m].start + _pMel[m].count > _p.numBins))
                err = "bad filterbank";
        }
    }
    if (!err)
    {
        _numLayers = r.u32();
        if (!r.ok || (_numLayers == 0) || (_numLayers > MAX_LAYERS))
            err = "bad layer count";
        uint32_t c = 1, h = _p.numFrames, w = _p.numMel;
        bool pooled = false;
        for (uint32_t i = 0; !err && (i < _numLayers); i++)
        {
            Layer& L = _layers[i];
            L.type = r.u32();
            L.inH = h; L.inW = w; L.inC = c;
            if ((L.type == 1) || (L.type == 2))
            {
                uint32_t inC = r.u32(); L.outC = r.u32(); L.kh = r.u32(); L.kw = r.u32(); L.stride = r.u32();
                if (!r.ok || pooled || (inC != c) || (L.kh == 0) || (L.kw == 0) || (L.stride == 0) || (L.outC == 0) || (L.outC > 1024))
                    { err = "bad conv layer"; break; }
                L.outH = (h + 2 * (L.kh / 2) - L.kh) / L.stride + 1;
                L.outW = (w + 2 * (L.kw / 2) - L.kw) / L.stride + 1;
                if (L.type == 1)
                {
                    L.pW = r.floats((size_t)L.outC * inC * L.kh * L.kw);
                    L.pB = r.floats(L.outC);
                    _numWeights += L.outC * inC * L.kh * L.kw + L.outC;
                }
                else
                {
                    L.pW = r.floats((size_t)inC * L.kh * L.kw);
                    L.pB = r.floats(inC);
                    L.pW2 = r.floats((size_t)L.outC * inC);
                    L.pB2 = r.floats(L.outC);
                    _numWeights += inC * L.kh * L.kw + inC + L.outC * inC + L.outC;
                }
                c = L.outC; h = L.outH; w = L.outW;
            }
            else if (L.type == 3)
            {
                if (pooled) { err = "two pools"; break; }
                pooled = true;
                L.outC = c; L.outH = 1; L.outW = 1;
                h = 1; w = 1;
            }
            else if (L.type == 4)
            {
                uint32_t in = r.u32(); L.outC = r.u32();
                if (!r.ok || (in != c * h * w) || (L.outC == 0) || (L.outC > 64)) { err = "bad dense layer"; break; }
                L.pW = r.floats((size_t)L.outC * in);
                L.pB = r.floats(L.outC);
                _numWeights += L.outC * in + L.outC;
                L.outH = 1; L.outW = 1;
                c = L.outC; h = 1; w = 1;
            }
            else
                { err = "unknown layer type"; break; }
            if (!r.ok)
                { err = "file truncated"; break; }
        }
        if (!err && ((_layers[_numLayers - 1].type != 4) || (_layers[_numLayers - 1].outC != 1)))
            err = "the last layer must be a dense layer with one output";
    }
    if (!err)
    {
        // Working memory: the activation buffers hold the largest layer input or output
        _actFloats = (size_t)_p.numFrames * _p.numMel;
        for (uint32_t i = 0; i < _numLayers; i++)
        {
            Layer& L = _layers[i];
            _actFloats = (_actFloats < (size_t)L.outC * L.outH * L.outW) ? (size_t)L.outC * L.outH * L.outW : _actFloats;
            if (L.type == 2)        // the depthwise result: inC x out size
                _actFloats = (_actFloats < (size_t)L.inC * L.outH * L.outW) ? (size_t)L.inC * L.outH * L.outW : _actFloats;
        }
        _pHist = (float*)mem(sizeof(float) * _p.frame);
        _pWin = (float*)mem(sizeof(float) * _p.frame);
        _pRe = (float*)mem(sizeof(float) * _p.frame);
        _pIm = (float*)mem(sizeof(float) * _p.frame);
        _pTwCos = (float*)mem(sizeof(float) * _p.frame / 2);
        _pTwSin = (float*)mem(sizeof(float) * _p.frame / 2);
        _pBitRev = (uint16_t*)mem(sizeof(uint16_t) * _p.frame);
        _pPower = (float*)mem(sizeof(float) * _p.numBins);
        _pMelRing = (float*)mem(sizeof(float) * _p.numFrames * _p.numMel);
        for (int i = 0; i < 3; i++)
            _pAct[i] = (float*)mem(sizeof(float) * _actFloats);
        _pScores = (float*)mem(sizeof(float) * _p.smooth);
        if (!_pHist || !_pWin || !_pRe || !_pIm || !_pTwCos || !_pTwSin || !_pBitRev || !_pPower || !_pMelRing ||
            !_pAct[0] || !_pAct[1] || !_pAct[2] || !_pScores)
            err = "no memory for the buffers";
    }
    if (err)
    {
        unload();
        if (ppErr)
            *ppErr = err;
        return false;
    }

    // Tables: periodic Hann (as features.py), twiddles, bit reversal
    for (uint32_t n = 0; n < _p.frame; n++)
        _pWin[n] = 0.5f - 0.5f * cosf(2.0f * PI_F * (float)n / (float)_p.frame);
    for (uint32_t k = 0; k < _p.frame / 2; k++)
    {
        _pTwCos[k] = cosf(2.0f * PI_F * (float)k / (float)_p.frame);
        _pTwSin[k] = sinf(2.0f * PI_F * (float)k / (float)_p.frame);
    }
    uint32_t bits = 0;
    while ((1u << bits) < _p.frame)
        bits++;
    for (uint32_t i = 0; i < _p.frame; i++)
    {
        uint32_t rev = 0;
        for (uint32_t b = 0; b < bits; b++)
            if (i & (1u << b))
                rev |= 1u << (bits - 1 - b);
        _pBitRev[i] = (uint16_t)rev;
    }
    _threshold = _p.fileThreshold;
    _dcX = _dcY = 0;
    _histIdx = 0;
    _samplesSeen = 0;
    _frameIdx = 0;
    _framesTotal = 0;
    _scoreCount = 0;
    _lastScore = 0;
    _inferences = 0;
    _detections = 0;
    _lastInferUs = _maxInferUs = 0;
    _lastDetFrame = -1000000000LL;
    _detectionPending = false;
    _paused = false;
    _holdoffUntilFrame = 0;
    _loaded = true;
    return true;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Settings

void WakeWord::setSensitivity(uint8_t sens)
{
    float base = _p.fileThreshold > 0 ? _p.fileThreshold : 0.85f;
    if (sens > 100)
        sens = 100;
    if (sens >= 50)
        _threshold = base + (0.5f - base) * (float)(sens - 50) / 50.0f;
    else
        _threshold = base + (0.98f - base) * (float)(50 - sens) / 50.0f;
}

void WakeWord::setPaused(bool paused, uint32_t holdoffFrames)
{
    if (paused == _paused)
        return;
    _paused = paused;
    _scoreCount = 0;                                    // the scores before the pause are not continued
    if (!paused)
        _holdoffUntilFrame = _framesTotal + holdoffFrames;
}

bool WakeWord::takeDetection()
{
    bool d = _detectionPending;
    _detectionPending = false;
    return d;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Audio in

void WakeWord::feed(const int16_t* pSamples, size_t numSamples)
{
    if (!_loaded || !pSamples)
        return;
    const float pole = _p.dcPole;
    for (size_t i = 0; i < numSamples; i++)
    {
        // DC blocker: y = x - x[-1] + pole * y[-1]
        float x = (float)pSamples[i];
        float y = x - _dcX + pole * _dcY;
        _dcX = x;
        _dcY = y;
        _pHist[_histIdx] = y;
        _histIdx = (_histIdx + 1 == _p.frame) ? 0 : _histIdx + 1;
        _samplesSeen++;
        // Frame k ends at sample frame + k * hop (as the reference: frames start at 0 every hop)
        if ((_samplesSeen >= _p.frame) && (((_samplesSeen - _p.frame) % _p.hop) == 0))
        {
            frame();
            bool due = (_framesTotal >= _p.numFrames) && ((_framesTotal % _p.strideHops) == 0);
            if (due && !_paused && (_framesTotal >= _holdoffUntilFrame))
            {
                _inferDue = true;
                if (_synchronous)
                    runInference();
            }
        }
    }
}

/// @brief One frame of features from the sample history: window, FFT, power, mel, log -> the ring
void WakeWord::frame()
{
    // The history ring holds the last `frame` samples; the oldest is at _histIdx
    uint32_t idx = _histIdx;
    for (uint32_t n = 0; n < _p.frame; n++)
    {
        _pRe[n] = _pHist[idx] * _pWin[n];
        _pIm[n] = 0.0f;
        idx = (idx + 1 == _p.frame) ? 0 : idx + 1;
    }
    fft();
    for (uint32_t k = 0; k < _p.numBins; k++)
        _pPower[k] = _pRe[k] * _pRe[k] + _pIm[k] * _pIm[k];
    // The mel frame into the ring (under the lock: runInference() may be copying the ring on another task)
    float melFrame[128];
    for (uint32_t m = 0; m < _p.numMel; m++)
    {
        const MelBand& b = _pMel[m];
        float acc = 0.0f;
        const float* pP = _pPower + b.start;
        for (uint32_t i = 0; i < b.count; i++)
            acc += pP[i] * b.pW[i];
        melFrame[m] = logf(acc + _p.logOffset);
    }
    lock();
    memcpy(_pMelRing + (size_t)_frameIdx * _p.numMel, melFrame, sizeof(float) * _p.numMel);
    _frameIdx = (_frameIdx + 1 == _p.numFrames) ? 0 : _frameIdx + 1;
    _framesTotal++;
    unlock();
}

/// @brief In-place radix-2 complex FFT of _pRe/_pIm (frame points, a power of two)
void WakeWord::fft()
{
    const uint32_t n = _p.frame;
    for (uint32_t i = 0; i < n; i++)
    {
        uint32_t j = _pBitRev[i];
        if (j > i)
        {
            float t = _pRe[i]; _pRe[i] = _pRe[j]; _pRe[j] = t;
            t = _pIm[i]; _pIm[i] = _pIm[j]; _pIm[j] = t;
        }
    }
    for (uint32_t len = 2; len <= n; len <<= 1)
    {
        uint32_t half = len >> 1;
        uint32_t step = n / len;                        // twiddle index step
        for (uint32_t start = 0; start < n; start += len)
        {
            uint32_t tw = 0;
            for (uint32_t k = 0; k < half; k++)
            {
                float wr = _pTwCos[tw];
                float wi = -_pTwSin[tw];                // e^(-2 pi i k / len)
                tw += step;
                uint32_t a = start + k;
                uint32_t b = a + half;
                float xr = _pRe[b] * wr - _pIm[b] * wi;
                float xi = _pRe[b] * wi + _pIm[b] * wr;
                _pRe[b] = _pRe[a] - xr;
                _pIm[b] = _pIm[a] - xi;
                _pRe[a] += xr;
                _pIm[a] += xi;
            }
        }
    }
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// The model

static inline float reluf(float v) { return v > 0.0f ? v : 0.0f; }

// Activations are channel-last, [time][mel][channel]: a position's channels are contiguous, so every layer reads
// its input once and the weights (a few KB) stay in cache - the buffers live in PSRAM, where traffic is what costs

void WakeWord::conv2d(const Layer& L, const float* pIn, float* pOut)
{
    const int ph = (int)(L.kh / 2), pw = (int)(L.kw / 2);
    const int inH = (int)L.inH, inW = (int)L.inW;
    const uint32_t inC = L.inC, outC = L.outC, taps = L.kh * L.kw;
    for (uint32_t oh = 0; oh < L.outH; oh++)
    {
        const int ih0 = (int)(oh * L.stride) - ph;
        for (uint32_t ow = 0; ow < L.outW; ow++)
        {
            const int iw0 = (int)(ow * L.stride) - pw;
            float* pO = pOut + ((size_t)oh * L.outW + ow) * outC;
            for (uint32_t co = 0; co < outC; co++)
                pO[co] = L.pB[co];
            for (uint32_t y = 0; y < L.kh; y++)
            {
                const int ih = ih0 + (int)y;
                if ((ih < 0) || (ih >= inH))
                    continue;
                for (uint32_t x = 0; x < L.kw; x++)
                {
                    const int iw = iw0 + (int)x;
                    if ((iw < 0) || (iw >= inW))
                        continue;
                    const float* pI = pIn + ((size_t)ih * inW + iw) * inC;
                    for (uint32_t ci = 0; ci < inC; ci++)
                    {
                        const float v = pI[ci];
                        const float* pW = L.pW + (size_t)ci * taps + y * L.kw + x;     // W[co][ci][y][x]: co stride inC*taps
                        for (uint32_t co = 0; co < outC; co++)
                            pO[co] += v * pW[(size_t)co * inC * taps];
                    }
                }
            }
            for (uint32_t co = 0; co < outC; co++)
                pO[co] = reluf(pO[co]);
        }
    }
}

void WakeWord::depthwise(const Layer& L, const float* pIn, float* pOut)
{
    const int ph = (int)(L.kh / 2), pw = (int)(L.kw / 2);
    const int inH = (int)L.inH, inW = (int)L.inW;
    const uint32_t C = L.inC, taps = L.kh * L.kw;
    for (uint32_t oh = 0; oh < L.outH; oh++)
    {
        const int ih0 = (int)(oh * L.stride) - ph;
        for (uint32_t ow = 0; ow < L.outW; ow++)
        {
            const int iw0 = (int)(ow * L.stride) - pw;
            float* pO = pOut + ((size_t)oh * L.outW + ow) * C;
            for (uint32_t c = 0; c < C; c++)
                pO[c] = L.pB[c];
            for (uint32_t y = 0; y < L.kh; y++)
            {
                const int ih = ih0 + (int)y;
                if ((ih < 0) || (ih >= inH))
                    continue;
                for (uint32_t x = 0; x < L.kw; x++)
                {
                    const int iw = iw0 + (int)x;
                    if ((iw < 0) || (iw >= inW))
                        continue;
                    const float* pI = pIn + ((size_t)ih * inW + iw) * C;
                    const float* pW = L.pW + y * L.kw + x;                              // W[c][y][x]: c stride taps
                    for (uint32_t c = 0; c < C; c++)
                        pO[c] += pI[c] * pW[(size_t)c * taps];
                }
            }
            for (uint32_t c = 0; c < C; c++)
                pO[c] = reluf(pO[c]);
        }
    }
}

void WakeWord::pointwise(const Layer& L, const float* pIn, float* pOut)
{
    const size_t positions = (size_t)L.outH * L.outW;
    const uint32_t inC = L.inC, outC = L.outC;
    for (size_t p = 0; p < positions; p++)
    {
        const float* pI = pIn + p * inC;
        float* pO = pOut + p * outC;
        uint32_t co = 0;
        // Four outputs at a time: each input is loaded once for four multiply-adds
        for (; co + 4 <= outC; co += 4)
        {
            const float* pW0 = L.pW2 + (size_t)co * inC;
            const float* pW1 = pW0 + inC;
            const float* pW2 = pW1 + inC;
            const float* pW3 = pW2 + inC;
            float a0 = L.pB2[co], a1 = L.pB2[co + 1], a2 = L.pB2[co + 2], a3 = L.pB2[co + 3];
            for (uint32_t ci = 0; ci < inC; ci++)
            {
                const float v = pI[ci];
                a0 += v * pW0[ci];
                a1 += v * pW1[ci];
                a2 += v * pW2[ci];
                a3 += v * pW3[ci];
            }
            pO[co] = reluf(a0); pO[co + 1] = reluf(a1); pO[co + 2] = reluf(a2); pO[co + 3] = reluf(a3);
        }
        for (; co < outC; co++)
        {
            const float* pW = L.pW2 + (size_t)co * inC;
            float acc = L.pB2[co];
            for (uint32_t ci = 0; ci < inC; ci++)
                acc += pI[ci] * pW[ci];
            pO[co] = reluf(acc);
        }
    }
}

/// @brief The window due: the frames normalised, through the layers, to a score; then the detection rule
void WakeWord::runInference()
{
    if (!_loaded || !_inferDue)
        return;
    uint32_t startUs = _clock ? _clock() : 0;
    // Input [numFrames][numMel], oldest frame first (a copy of the ring, under the lock), then minus the maximum,
    // floored, scaled
    float* pIn = _pAct[0];
    lock();
    uint32_t idx = _frameIdx;                           // the oldest frame's slot (the ring is full)
    int64_t frameNow = (int64_t)_framesTotal - 1;
    memcpy(pIn, _pMelRing + (size_t)idx * _p.numMel, sizeof(float) * (_p.numFrames - idx) * _p.numMel);
    if (idx)
        memcpy(pIn + (size_t)(_p.numFrames - idx) * _p.numMel, _pMelRing, sizeof(float) * idx * _p.numMel);
    _inferDue = false;
    unlock();
    float mx = -1e30f;
    const size_t inCount = (size_t)_p.numFrames * _p.numMel;
    for (size_t i = 0; i < inCount; i++)
        if (pIn[i] > mx)
            mx = pIn[i];
    const float range = _p.normRange;
    for (size_t i = 0; i < inCount; i++)
    {
        float v = pIn[i] - mx;
        if (v < -range)
            v = -range;
        pIn[i] = v / range;
    }

    // Layers, ping-pong between the buffers
    const float* pCur = _pAct[0];
    float* pNext = _pAct[1];
    float* pTmp = _pAct[2];
    float logit = 0.0f;
    for (uint32_t i = 0; i < _numLayers; i++)
    {
        const Layer& L = _layers[i];
        if (L.type == 1)
            conv2d(L, pCur, pNext);
        else if (L.type == 2)
        {
            depthwise(L, pCur, pTmp);
            pointwise(L, pTmp, pNext);
        }
        else if (L.type == 3)
        {
            // Global average pool over the positions, channel-last input
            const size_t hw = (size_t)L.inH * L.inW;
            for (uint32_t c = 0; c < L.inC; c++)
                pNext[c] = 0.0f;
            for (size_t k = 0; k < hw; k++)
            {
                const float* pI = pCur + k * L.inC;
                for (uint32_t c = 0; c < L.inC; c++)
                    pNext[c] += pI[c];
            }
            for (uint32_t c = 0; c < L.inC; c++)
                pNext[c] /= (float)hw;
        }
        else if (L.type == 4)
        {
            const uint32_t in = L.inC * L.inH * L.inW;
            for (uint32_t o = 0; o < L.outC; o++)
            {
                float acc = L.pB[o];
                const float* pW = L.pW + (size_t)o * in;
                for (uint32_t k = 0; k < in; k++)
                    acc += pW[k] * pCur[k];
                pNext[o] = acc;
            }
            logit = pNext[0];
        }
        // The output becomes the next input; the old input buffer is free for the next output
        float* pOld = (float*)pCur;
        pCur = pNext;
        pNext = pOld;
    }
    float score = 1.0f / (1.0f + expf(-logit));
    _lastScore = score;
    _inferences++;
    if (_clock)
    {
        uint32_t us = _clock() - startUs;
        _lastInferUs = us;
        if (us > _maxInferUs)
            _maxInferUs = us;
    }
    if (_scoreCB)
        _scoreCB(_scoreArg, (uint32_t)frameNow, score);

    // Detection: the mean of the last `smooth` scores at or above the threshold, outside the refractory time
    _pScores[_scoreCount % _p.smooth] = score;
    _scoreCount++;
    if (_scoreCount >= _p.smooth)
    {
        float mean = 0.0f;
        for (uint32_t i = 0; i < _p.smooth; i++)
            mean += _pScores[i];
        mean /= (float)_p.smooth;
        int64_t refractoryFrames = (int64_t)_p.refractoryMs * _p.sampleRate / 1000 / _p.hop;
        if ((mean >= _threshold) && (frameNow - _lastDetFrame > refractoryFrames))
        {
            _lastDetFrame = frameNow;
            _detections++;
            _detectionPending = true;
        }
    }
}

}
