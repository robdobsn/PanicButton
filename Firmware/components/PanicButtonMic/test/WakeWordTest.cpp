// Host test for WakeWord: runs a 16 kHz 16-bit mono WAV through the detector exactly as the device does (256-sample
// blocks) and prints the scores as JSON, to compare with the Python reference (devdocs/tools/kws/train.py writes
// vec_*.json next to vec_*.wav). Usage: WakeWordTest <model.kws> <file.wav> [sensitivity]
#include "../WakeWord.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static std::vector<uint8_t> readFile(const char* path)
{
    std::vector<uint8_t> data;
    FILE* f = fopen(path, "rb");
    if (!f) return data;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    data.resize(n);
    if (fread(data.data(), 1, n, f) != (size_t)n) data.clear();
    fclose(f);
    return data;
}

static std::vector<int16_t> wavSamples(const std::vector<uint8_t>& w)
{
    std::vector<int16_t> s;
    if (w.size() < 44 || memcmp(w.data(), "RIFF", 4) || memcmp(w.data() + 8, "WAVE", 4)) return s;
    size_t pos = 12;
    while (pos + 8 <= w.size())
    {
        uint32_t len = w[pos + 4] | (w[pos + 5] << 8) | (w[pos + 6] << 16) | ((uint32_t)w[pos + 7] << 24);
        if (!memcmp(w.data() + pos, "data", 4))
        {
            size_t n = std::min<size_t>(len, w.size() - pos - 8) / 2;
            s.resize(n);
            memcpy(s.data(), w.data() + pos + 8, n * 2);
            return s;
        }
        pos += 8 + len + (len & 1);
    }
    return s;
}

static uint32_t clockUs()
{
    using namespace std::chrono;
    return (uint32_t)duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

struct Trace { std::vector<uint32_t> frames; std::vector<float> scores; };
static void onScore(void* pArg, uint32_t frameIdx, float score)
{
    Trace* t = (Trace*)pArg;
    t->frames.push_back(frameIdx);
    t->scores.push_back(score);
}

int main(int argc, char** argv)
{
    if (argc < 3) { fprintf(stderr, "usage: WakeWordTest <model.kws> <file.wav> [sensitivity]\n"); return 2; }
    auto model = readFile(argv[1]);
    auto wav = readFile(argv[2]);
    auto pcm = wavSamples(wav);
    if (model.empty() || pcm.empty()) { fprintf(stderr, "can't read the model or the wav\n"); return 2; }
    panicbuttonmic::WakeWord ww;
    ww.setClock(clockUs);
    const char* err = nullptr;
    if (!ww.load(model.data(), model.size(), &err)) { fprintf(stderr, "load failed: %s\n", err); return 1; }
    if (argc > 3) ww.setSensitivity((uint8_t)atoi(argv[3]));
    Trace trace;
    ww.setScoreCallback(onScore, &trace);
    std::vector<uint32_t> dets;
    for (size_t i = 0; i < pcm.size(); i += 256)
    {
        ww.feed(pcm.data() + i, std::min<size_t>(256, pcm.size() - i));
        if (ww.takeDetection()) dets.push_back(ww.framesTotal() - 1);
    }
    printf("{\"hops\":[");
    for (size_t i = 0; i < trace.frames.size(); i++) printf("%s%u", i ? "," : "", trace.frames[i]);
    printf("],\"scores\":[");
    for (size_t i = 0; i < trace.scores.size(); i++) printf("%s%.6f", i ? "," : "", trace.scores[i]);
    printf("],\"detections\":[");
    for (size_t i = 0; i < dets.size(); i++) printf("%s%u", i ? "," : "", dets[i]);
    printf("],\"threshold\":%.4f,\"weights\":%u,\"memoryBytes\":%u,\"inferences\":%u,\"maxInferUs\":%u}\n",
           ww.threshold(), ww.numWeights(), (unsigned)ww.memoryBytes(), ww.inferences(), ww.maxInferUs());
    return 0;
}
