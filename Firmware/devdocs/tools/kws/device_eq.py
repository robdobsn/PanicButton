"""What the button does to sound: from record_device.py's pairs of played and recorded chunks, the magnitude
response of the speaker-room-mic path (per chunk, so the spread is kept) and the mic's own noise spectrum, saved
for train.py to put on the synthetic clips ("device simulation"), so every synthetic negative also sounds as the
button hears it.

    uv run --with numpy --with scipy --with soundfile python device_eq.py <device dir>   ->  <device dir>/eq.npz
      responses: (N, 257) power ratios recorded/played per FFT bin (smoothed, normalised to a mean of 1 over 300-3000 Hz)
      noise:     (257,) mean power spectrum of the recording lead-ins (counts^2 per bin, the window of features.py)
"""
import glob
import os
import sys

import numpy as np
import soundfile as sf
from scipy.ndimage import uniform_filter1d
from scipy.signal import fftconvolve

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import features as F  # noqa: E402

SR = F.SAMPLE_RATE


def power_frames(x):
    """Power spectra of the frames (features.py framing), no DC blocker."""
    x = np.asarray(x, dtype=np.float32)
    n = (len(x) - F.FRAME) // F.HOP + 1
    idx = np.arange(F.FRAME)[None, :] + F.HOP * np.arange(n)[:, None]
    frames = x[idx] * F.hann()[None, :]
    spec = np.fft.rfft(frames.astype(np.float64), axis=1)
    return (spec.real ** 2 + spec.imag ** 2)


def envelope(x, win=400):
    return fftconvolve(np.abs(x.astype(np.float32)), np.ones(win, dtype=np.float32) / win, mode="same")


def align(played, recorded):
    ep, er = envelope(played), envelope(recorded)
    ep = (ep - ep.mean()) / (ep.std() + 1e-6)
    er = (er - er.mean()) / (er.std() + 1e-6)
    d = 16
    corr = fftconvolve(er[::d], ep[::d][::-1], mode="full")
    return (int(np.argmax(corr)) - (len(ep[::d]) - 1)) * d


def main():
    dev = sys.argv[1]
    responses, noises = [], []
    freqs = np.arange(F.NUM_BINS) * SR / F.FRAME
    band = (freqs >= 300) & (freqs <= 3000)
    for rec_path in sorted(glob.glob(os.path.join(dev, "chunks", "rec_*.wav"))):
        played_path = rec_path.replace("rec_", "played_")
        if not os.path.exists(played_path):
            continue
        rec, _ = sf.read(rec_path, dtype="int16")
        played, _ = sf.read(played_path, dtype="int16")
        rec = F.dc_block_fast(rec)
        lag = align(played, rec)
        if lag < 0 or lag > 3 * SR:
            continue
        n = min(len(played), len(rec) - lag)
        if n < 2 * SR:
            continue
        p = power_frames(played[:n])
        r = power_frames(rec[lag:lag + n])
        # Speech frames only: where the played audio has energy
        e = p.sum(axis=1)
        keep = e > 0.05 * e.max()
        if keep.sum() < 20:
            continue
        ratio = r[keep].mean(axis=0) / (p[keep].mean(axis=0) + 1e-3)
        ratio = uniform_filter1d(ratio, 7)
        ratio /= ratio[band].mean() + 1e-12
        responses.append(ratio.astype(np.float32))
        noises.append(power_frames(rec[800:int(0.75 * SR)]).mean(axis=0))
    responses = np.array(responses)
    noise = np.mean(noises, axis=0).astype(np.float32)
    np.savez(os.path.join(dev, "eq.npz"), responses=responses, noise=noise, freqs=freqs.astype(np.float32))
    med = np.median(responses, axis=0)
    def db(v):
        return 10 * np.log10(v + 1e-12)
    print(f"{len(responses)} chunk responses. Median path response (dB re 300-3000 Hz) at:")
    for f in (100, 200, 500, 1000, 2000, 3000, 4000, 5000, 6000, 7000):
        i = int(round(f / (SR / F.FRAME)))
        print(f"  {f:5d} Hz: {db(med[i]):+6.1f} dB   (chunks' spread {db(np.percentile(responses[:, i], 10)):+.1f} .. {db(np.percentile(responses[:, i], 90)):+.1f})")
    print("mic noise floor, counts^2 per bin, at 100/1000/4000/7000 Hz:",
          " ".join(f"{noise[int(round(f / (SR / F.FRAME)))]:.1f}" for f in (100, 1000, 4000, 7000)))


if __name__ == "__main__":
    main()
