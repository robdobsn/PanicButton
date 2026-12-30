"""The wake word detector's audio front end, the reference the firmware's C++ (components/PanicButtonMic) must match.

16 kHz 16-bit mono PCM in counts (the mic's own scale: a quiet room is 1-3 counts RMS, speech across a desk
tens), then:
  1. DC blocker  y[n] = x[n] - x[n-1] + DC_POLE * y[n-1]        (the mic sits several hundred counts off zero)
  2. Frames of FRAME samples (32 ms) every HOP samples (16 ms), a periodic Hann window
  3. Power spectrum |rfft|^2, FRAME/2 + 1 bins
  4. NUM_MEL triangular mel filters (HTK mel scale) between MEL_FMIN and MEL_FMAX Hz, log(power + LOG_OFFSET)
  5. A window of NUM_FRAMES frames (1.6 s) is normalised for the model: minus its maximum, floored at -NORM_RANGE,
     divided by NORM_RANGE, so the input is in [-1, 0] whatever the gain
The mel filterbank is written into the model file (so the C++ builds nothing that could differ); everything else
is a formula both sides implement. Float32 throughout; the two sides agree to about 1e-4 on the features.
"""
import numpy as np

SAMPLE_RATE = 16000
FRAME = 512
HOP = 256
NUM_MEL = 40
MEL_FMIN = 60.0
MEL_FMAX = 7600.0
LOG_OFFSET = 1.0
NUM_FRAMES = 100         # 100 x 16 ms = 1.6 s (the word takes 0.6-1.5 s, slow and with a pause 2 s: those are sped up to fit)
NORM_RANGE = 12.0
DC_POLE = 0.995
NUM_BINS = FRAME // 2 + 1


def hann():
    n = np.arange(FRAME, dtype=np.float64)
    return (0.5 - 0.5 * np.cos(2.0 * np.pi * n / FRAME)).astype(np.float32)


def hz_to_mel(f):
    return 2595.0 * np.log10(1.0 + np.asarray(f, dtype=np.float64) / 700.0)


def mel_to_hz(m):
    return 700.0 * (10.0 ** (np.asarray(m, dtype=np.float64) / 2595.0) - 1.0)


def mel_filterbank():
    """(NUM_MEL, NUM_BINS) float32 triangular filters, peak 1."""
    edges = mel_to_hz(np.linspace(hz_to_mel(MEL_FMIN), hz_to_mel(MEL_FMAX), NUM_MEL + 2))
    bins_hz = np.arange(NUM_BINS, dtype=np.float64) * SAMPLE_RATE / FRAME
    fb = np.zeros((NUM_MEL, NUM_BINS), dtype=np.float64)
    for m in range(NUM_MEL):
        lo, mid, hi = edges[m], edges[m + 1], edges[m + 2]
        up = (bins_hz - lo) / (mid - lo)
        down = (hi - bins_hz) / (hi - mid)
        fb[m] = np.maximum(0.0, np.minimum(up, down))
    return fb.astype(np.float32)


def sparse_filterbank(fb=None):
    """The filterbank as (start bin, weights) per mel band, the form the model file stores."""
    fb = mel_filterbank() if fb is None else fb
    out = []
    for m in range(fb.shape[0]):
        nz = np.nonzero(fb[m] > 0)[0]
        start, end = int(nz[0]), int(nz[-1]) + 1
        out.append((start, fb[m, start:end].astype(np.float32)))
    return out


def dc_block(x, state=None):
    """One-pole DC blocker on float samples; state (x_prev, y_prev) for streaming."""
    x = np.asarray(x, dtype=np.float32)
    x_prev, y_prev = (0.0, 0.0) if state is None else state
    y = np.empty_like(x)
    xp, yp = np.float32(x_prev), np.float32(y_prev)
    pole = np.float32(DC_POLE)
    for i in range(len(x)):
        yi = x[i] - xp + pole * yp
        y[i] = yi
        xp, yp = x[i], yi
    return y, (float(xp), float(yp))


def dc_block_fast(x):
    """The same filter via scipy (for whole clips; identical to about 1e-3 counts)."""
    from scipy.signal import lfilter
    return lfilter([1.0, -1.0], [1.0, -DC_POLE], np.asarray(x, dtype=np.float64)).astype(np.float32)


_WIN = hann()
_FB = mel_filterbank()


def log_mel(pcm, dc=True):
    """(num_frames, NUM_MEL) float32 log-mel features of int16/float samples in counts."""
    x = np.asarray(pcm, dtype=np.float32)
    if dc:
        x = dc_block_fast(x)
    n = (len(x) - FRAME) // HOP + 1
    if n <= 0:
        return np.zeros((0, NUM_MEL), dtype=np.float32)
    idx = np.arange(FRAME)[None, :] + HOP * np.arange(n)[:, None]
    frames = x[idx] * _WIN[None, :]
    spec = np.fft.rfft(frames.astype(np.float64), axis=1)
    power = (spec.real ** 2 + spec.imag ** 2).astype(np.float32)
    mel = power @ _FB.T
    return np.log(mel + np.float32(LOG_OFFSET)).astype(np.float32)


def normalise(window):
    """Model input from a (NUM_FRAMES, NUM_MEL) log-mel window: in [-1, 0], gain-free."""
    w = window - window.max()
    w = np.maximum(w, -NORM_RANGE) / NORM_RANGE
    return w.astype(np.float32)


def samples_for_frames(num_frames):
    return FRAME + HOP * (num_frames - 1)


WINDOW_SAMPLES = samples_for_frames(NUM_FRAMES)     # 25856 samples, 1.616 s of audio per model input

if __name__ == "__main__":
    fb = mel_filterbank()
    sp = sparse_filterbank(fb)
    print(f"{NUM_MEL} mel bands over {NUM_BINS} bins, {sum(len(w) for _, w in sp)} weights, window {WINDOW_SAMPLES} samples")
    rng = np.random.default_rng(0)
    pcm = (rng.standard_normal(WINDOW_SAMPLES) * 20 + 700).astype(np.int16)
    f = log_mel(pcm)
    print("features", f.shape, "range", float(f.min()), float(f.max()))
    print("normalised", normalise(f[-NUM_FRAMES:]).min(), normalise(f[-NUM_FRAMES:]).max())
