"""Train the wake word model on the synthetic speech from gen_polly.py / gen_piper.py and export it
as the .kws file the firmware loads (components/PanicButtonMic), with test vectors for checking the device's arithmetic.

    uv run --with torch --with numpy --with scipy --with soundfile python train.py <data dir> <out dir>
        [--epochs 30] [--per-epoch 16000] [--batch 64] [--workers 8] [--widths 16,24,32,32,48,48] [--bg <dir of wavs>]
        [--eval-only <model.pt>]

<data dir> has pos/*.wav and neg/*.wav (16 kHz mono 16-bit). Validation holds out whole voices (see HELD_OUT), so
the numbers are for speakers the model never heard. Every training example is made on the fly: a clip placed in a
1.6 s window at a random position (the whole word inside = positive; most of it outside = negative), optional
speed change, synthetic room reverb, background noise or other speech at a random SNR, a random level down to the
mic's few counts, a DC offset, int16 rounding, then the front end of features.py and a little feature-domain
jitter. Outputs in <out dir>: model.pt, wake_word.kws, report.txt, test vectors (vec_*.wav + vec_*.json).
"""
import argparse
import glob
import json
import math
import os
import random
import struct
import sys
import time

import numpy as np
import soundfile as sf
from scipy.signal import butter, fftconvolve, lfilter, resample_poly

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import features as F  # noqa: E402

# Voices kept out of training entirely (Polly ids, Piper voice names; libritts speakers ending in 0 also held out)
HELD_OUT = {"polly_Amy", "polly_Matthew", "polly_Olivia", "polly_Niamh", "polly_Kajal", "piper_en_GB-alba-medium",
            "piper_en_US-joe-medium", "piper_en_GB-northern_english_male-medium"}
W = F.WINDOW_SAMPLES
PRE = 4000                  # background before the window so the DC blocker has settled, as it has on the device
SPEEDS = [0.85, 0.9, 0.95, 1.0, 1.0, 1.05, 1.1, 1.15]
MIX = {"pos": 0.30, "partial": 0.14, "neg": 0.44, "noise": 0.12}     # negatives weigh more: a false wake costs more than a miss


# ---------------------------------------------------------------------------------------------------- audio helpers
def read_wav(path):
    a, r = sf.read(path, dtype="int16")
    if a.ndim > 1:
        a = a[:, 0]
    assert r == F.SAMPLE_RATE, path
    return a.astype(np.float32)


def trim(a, rel=0.02, pad=800):
    env = np.abs(a)
    thr = env.max() * rel
    idx = np.nonzero(env > thr)[0]
    if len(idx) == 0:
        return a
    return a[max(0, idx[0] - pad):min(len(a), idx[-1] + pad)]


def speed(a, factor):
    if factor == 1.0:
        return a
    num = int(round(1000 / factor))
    return resample_poly(a, num, 1000).astype(np.float32)


def coloured_noise(n, rng):
    kind = rng.integers(0, 3)
    white = rng.standard_normal(n).astype(np.float32)
    if kind == 0:
        return white
    spec = np.fft.rfft(white)
    f = np.arange(len(spec), dtype=np.float32)
    f[0] = 1.0
    spec = spec / (f ** (0.5 if kind == 1 else 1.0))
    out = np.fft.irfft(spec, n).astype(np.float32)
    return out / (np.std(out) + 1e-6)


def synth_rir(rng):
    rt60 = rng.uniform(0.15, 0.8)
    n = int(F.SAMPLE_RATE * rt60 * 0.7)
    t = np.arange(n, dtype=np.float32) / F.SAMPLE_RATE
    decay = np.exp(-6.9 * t / rt60)
    rir = rng.standard_normal(n).astype(np.float32) * decay
    rir[0] = 0.0
    direct = rng.uniform(1.5, 6.0)
    rir *= 1.0 / (np.sqrt(np.sum(rir ** 2)) + 1e-6) / direct
    rir[0] = 1.0
    return rir


def rms(a):
    return float(np.sqrt(np.mean(a.astype(np.float64) ** 2)) + 1e-6)


def colour(sig, rng):
    """A speaker and a microphone in the way: a random high-pass (80-400 Hz) and low-pass (2.5-7 kHz), first or
    second order, as the button hears a voice from across the room or a TV"""
    nyq = F.SAMPLE_RATE / 2.0
    if rng.random() < 0.7:
        b, a = butter(rng.integers(1, 3), rng.uniform(80.0, 400.0) / nyq, btype="high")
        sig = lfilter(b, a, sig).astype(np.float32)
    if rng.random() < 0.7:
        b, a = butter(rng.integers(1, 3), rng.uniform(2500.0, 7000.0) / nyq, btype="low")
        sig = lfilter(b, a, sig).astype(np.float32)
    return sig


DEVICE_EQ = None        # (responses (N, 257), noise (257,)) from device_eq.py, when --extra has an eq.npz


def device_sim(sig, rng):
    """A measured path response on the signal (FFT magnitude shaping, one of the chunks' curves), plus the mic's
    noise floor at a random scale. The signal is at its final level in counts when this is applied."""
    responses, noise = DEVICE_EQ
    n = len(sig)
    spec = np.fft.rfft(sig.astype(np.float64))
    f = np.fft.rfftfreq(n, 1.0 / F.SAMPLE_RATE)
    # One of the measured curves, applied only partly most of the time (a random power 0.3-1): the measurement is
    # of one PC speaker in one spot, and a voice in the room is somewhere between that and the clean clip
    curve = responses[rng.integers(len(responses))] ** rng.uniform(0.3, 1.0)
    bins = np.arange(F.NUM_BINS) * F.SAMPLE_RATE / F.FRAME
    gain = np.sqrt(np.interp(f, bins, curve))
    out = np.fft.irfft(spec * gain, n).astype(np.float32)
    # The floor: white noise shaped by the measured spectrum (per-bin power is for a Hann window of FRAME samples)
    white = np.fft.rfft(rng.standard_normal(n))
    shape = np.sqrt(np.interp(f, bins, noise) / (F.FRAME * 0.375))
    floor = np.fft.irfft(white * shape, n).astype(np.float32) * rng.uniform(0.6, 1.6)
    return out + floor


class Clips:
    """The clip lists, split by voice into train and validation."""

    def __init__(self, data_dir, bg_dir=None, extra_dir=None, extra_weight=6):
        self.pos = sorted(glob.glob(os.path.join(data_dir, "pos", "*.wav")))
        self.neg = sorted(glob.glob(os.path.join(data_dir, "neg", "*.wav")))
        self.bg = []
        for d in (bg_dir.split(",") if bg_dir else []):
            self.bg += sorted(glob.glob(os.path.join(d, "**", "*.wav"), recursive=True))
        self.train_pos = [p for p in self.pos if not self.held_out(p)]
        self.val_pos = [p for p in self.pos if self.held_out(p)]
        self.train_neg = [p for p in self.neg if not self.held_out(p)]
        self.val_neg = [p for p in self.neg if self.held_out(p)]
        # The near misses are the negatives the model confuses with the word: three times as often
        hard = self.hard_negatives(data_dir)
        self.train_neg += [p for p in self.train_neg if os.path.basename(p) in hard] * 2
        # Device-domain clips (record_device.py): the ones made from held-out voices validate, the rest train, each
        # listed extra_weight times so the few of them are heard often
        global DEVICE_EQ
        if extra_dir and os.path.exists(os.path.join(extra_dir, "eq.npz")):
            z = np.load(os.path.join(extra_dir, "eq.npz"))
            DEVICE_EQ = (z["responses"].astype(np.float32), z["noise"].astype(np.float32))
            print(f"device simulation: {len(DEVICE_EQ[0])} measured responses")
        self.extra_pos = sorted(glob.glob(os.path.join(extra_dir, "pos", "*.wav"))) if extra_dir else []
        self.extra_neg = sorted(glob.glob(os.path.join(extra_dir, "neg", "*.wav"))) if extra_dir else []
        # (the device negatives half as often again: the first run with device clips learnt "heard through the
        # button" as a sign of the word, with 19 of 175 device negatives accepted)
        for lst, train, val, w in ((self.extra_pos, self.train_pos, self.val_pos, extra_weight),
                                   (self.extra_neg, self.train_neg, self.val_neg, extra_weight * 3 // 2)):
            for p in lst:
                orig = os.path.basename(p).split("_", 3)[-1] if os.path.basename(p).startswith("dev_") else os.path.basename(p)
                (val if self.held_out(orig) else train).extend([p] * w)

    @staticmethod
    def hard_negatives(data_dir):
        """File names of the negatives whose text has a part of the word in it (from the generators' manifests)."""
        hard = set()
        for mf in ("polly_manifest.tsv", "piper_manifest.tsv"):
            path = os.path.join(data_dir, mf)
            if not os.path.exists(path):
                continue
            for line in open(path, encoding="utf-8"):
                parts = line.rstrip("\n").split("\t")
                if len(parts) < 3 or parts[1] != "neg":
                    continue
                t = parts[2].lower()
                if any(k in t for k in (phrases.NAME.lower(), *phrases.SOUND_ALIKES, "loose", "panic", "pan ", "pan,", "pat", "nick", "manic", "anic")):
                    hard.add(os.path.basename(parts[0]))
        return hard

    @staticmethod
    def held_out(path):
        name = os.path.basename(path)
        if name.startswith("dev_"):
            name = name.split("_", 3)[-1]
        parts = name.split("_")
        if name.startswith("polly_"):
            return f"polly_{parts[1]}" in HELD_OUT
        voice = "_".join(parts[:-2])         # piper_<voice>_<speaker>_<n>.wav
        if voice in HELD_OUT:
            return True
        if "libritts" in voice:
            return parts[-2].endswith("0")
        return False


class Examples:
    """Makes one training example (features, label) from the clips; picklable for DataLoader workers."""

    def __init__(self, clips, train=True):
        self.pos = clips.train_pos if train else clips.val_pos
        self.neg = clips.train_neg if train else clips.val_neg
        self.bg = clips.bg
        self.train = train
        self.cache = {}

    def clip(self, path):
        a = self.cache.get(path)
        if a is None:
            a = trim(read_wav(path))
            if len(self.cache) < 4000:
                self.cache[path] = a
        return a

    def kind(self, rng):
        r = rng.random()
        acc = 0.0
        for k, p in MIX.items():
            acc += p
            if r < acc:
                return k
        return "neg"

    def background(self, n, rng):
        """n samples of background at unit RMS: coloured noise, other speech, or a background file."""
        r = rng.random()
        if self.bg and r < 0.35:
            a = self.clip(self.bg[rng.integers(len(self.bg))])
            if len(a) >= n:
                s = rng.integers(0, len(a) - n + 1)
                a = a[s:s + n]
            else:
                a = np.tile(a, n // max(1, len(a)) + 1)[:n]
            return a / rms(a)
        if r < 0.6:
            # babble: two or three other clips, overlapped
            out = np.zeros(n, dtype=np.float32)
            for _ in range(rng.integers(1, 4)):
                a = self.clip(self.neg[rng.integers(len(self.neg))])
                s = rng.integers(-len(a) // 2, n - len(a) // 2)
                lo, hi = max(0, s), min(n, s + len(a))
                if hi > lo:
                    out[lo:hi] += a[lo - s:hi - s]
            if rms(out) < 1e-3:
                out = coloured_noise(n, rng)
            return out / rms(out)
        return coloured_noise(n, rng)

    def make(self, seed):
        rng = np.random.default_rng(seed)
        kind = self.kind(rng)
        total = PRE + W
        sig = np.zeros(total, dtype=np.float32)
        label = 0.0
        device_clip = False
        if kind in ("pos", "partial"):
            path = self.pos[rng.integers(len(self.pos))]
            device_clip = os.path.basename(path).startswith("dev_")
            a = self.clip(path)
            a = speed(a, SPEEDS[rng.integers(len(SPEEDS))])
            if len(a) > W - 1600:
                a = speed(a, len(a) / (W - 1600) * rng.uniform(1.02, 1.15))
                if len(a) > W - 800:
                    a = a[:W - 800]
            if kind == "pos":
                end = rng.integers(len(a) + 400, W + 1)             # the whole word inside, ending anywhere
                start = PRE + end - len(a)
                label = 1.0
            else:
                frac = rng.uniform(0.1, 0.55)                        # only this much of the word inside
                if rng.random() < 0.5:
                    start = PRE + W - int(len(a) * frac)             # its start, running off the end
                else:
                    start = PRE - int(len(a) * (1 - frac))           # its end, the start cut off
            lo, hi = max(0, start), min(total, start + len(a))
            sig[lo:hi] += a[lo - start:hi - start]
        elif kind == "neg":
            path = self.neg[rng.integers(len(self.neg))]
            device_clip = os.path.basename(path).startswith("dev_")
            a = self.clip(path)
            a = speed(a, SPEEDS[rng.integers(len(SPEEDS))])
            start = rng.integers(PRE - len(a) + 1600, PRE + W - 1600)
            lo, hi = max(0, start), min(total, start + len(a))
            sig[lo:hi] += a[lo - start:hi - start]
        sig_rms = rms(sig[PRE:]) if kind != "noise" else 0.0

        # The speaker and microphone in the way, then the room
        if kind != "noise" and not device_clip and rng.random() < 0.6:
            sig = colour(sig, rng)
        if kind != "noise" and not device_clip and rng.random() < 0.4:
            sig = fftconvolve(sig, synth_rir(rng))[:total].astype(np.float32)

        # Background at an SNR
        if kind == "noise":
            sig = self.background(total, rng)
            level = rng.uniform(0.0, 1.0)
            sig = sig * level
        elif rng.random() < 0.85:
            bg = self.background(total, rng)
            snr_db = rng.uniform(-2.0, 30.0) if kind == "pos" else rng.uniform(-5.0, 30.0)
            sig = sig + bg * (sig_rms / (10 ** (snr_db / 20.0)))

        # Level in the mic's counts (log-uniform peak 6..6000), a DC offset, int16. Half of the synthetic examples
        # go through the measured speaker-room-mic path at the button's own levels (peak 8..400) instead
        peak = np.abs(sig).max() + 1e-6
        if (DEVICE_EQ is not None) and not device_clip and rng.random() < 0.5:
            target = 10 ** rng.uniform(math.log10(8.0), math.log10(400.0))
            sig = device_sim(sig * (target / peak), rng)
        else:
            target = 10 ** rng.uniform(math.log10(6.0), math.log10(6000.0))
            sig = sig * (target / peak)
        sig = sig + rng.uniform(-900.0, 1300.0)
        if rng.random() < 0.5:
            sig = sig + rng.standard_normal(total).astype(np.float32) * rng.uniform(0.3, 2.0)   # the mic's own hiss
        pcm = np.clip(np.round(sig), -32768, 32767).astype(np.int16)

        feats = F.log_mel(pcm)[-F.NUM_FRAMES:]
        if self.train:
            if rng.random() < 0.5:
                tilt = np.linspace(-1.0, 1.0, F.NUM_MEL, dtype=np.float32) * rng.uniform(-1.5, 1.5)
                feats = feats + tilt[None, :] + rng.standard_normal(F.NUM_MEL).astype(np.float32) * 0.15
            if rng.random() < 0.25:
                f0 = rng.integers(0, F.NUM_MEL - 6)
                feats[:, f0:f0 + rng.integers(1, 6)] = feats.min()
            if rng.random() < 0.2 and kind != "pos":
                t0 = rng.integers(0, F.NUM_FRAMES - 10)
                feats[t0:t0 + rng.integers(1, 10), :] = feats.min()
        return F.normalise(feats), np.float32(label), kind


# ---------------------------------------------------------------------------------------------------- torch side
def build_model(widths, strides=(1, 2, 1, 2, 1)):
    import torch.nn as nn

    class DS(nn.Module):
        def __init__(self, cin, cout, stride):
            super().__init__()
            self.dw = nn.Conv2d(cin, cin, 3, stride=stride, padding=1, groups=cin, bias=False)
            self.bn1 = nn.BatchNorm2d(cin)
            self.pw = nn.Conv2d(cin, cout, 1, bias=False)
            self.bn2 = nn.BatchNorm2d(cout)

        def forward(self, x):
            import torch.nn.functional as Fn
            x = Fn.relu(self.bn1(self.dw(x)))
            return Fn.relu(self.bn2(self.pw(x)))

    class Net(nn.Module):
        def __init__(self):
            super().__init__()
            w = widths
            self.conv = nn.Conv2d(1, w[0], 3, stride=2, padding=1, bias=False)
            self.bn = nn.BatchNorm2d(w[0])
            self.blocks = nn.ModuleList([DS(w[i], w[i + 1], strides[i]) for i in range(5)])
            self.fc = nn.Linear(w[5], 1)

        def forward(self, x):
            import torch.nn.functional as Fn
            x = Fn.relu(self.bn(self.conv(x)))
            for b in self.blocks:
                x = b(x)
            x = x.mean(dim=(2, 3))
            return self.fc(x).squeeze(1)

    return Net()


class TorchSet:
    def __init__(self, ex, n, epoch_seed):
        self.ex = ex
        self.n = n
        self.seed = epoch_seed

    def __len__(self):
        return self.n

    def __getitem__(self, i):
        import torch
        f, y, kind = self.ex.make(self.seed * 1000003 + i)
        return torch.from_numpy(f)[None, :, :], torch.tensor(y), kind


def collate(batch):
    import torch
    return torch.stack([x[0] for x in batch]), torch.stack([x[1] for x in batch])


def fold_bn(conv_w, bn):
    """Conv weights and bias with the following BatchNorm folded in."""
    g = bn.weight.detach().numpy() / np.sqrt(bn.running_var.detach().numpy() + bn.eps)
    w = conv_w.detach().numpy() * g[:, None, None, None]
    b = bn.bias.detach().numpy() - bn.running_mean.detach().numpy() * g
    return w.astype(np.float32), b.astype(np.float32)


def export_kws(model, path, threshold, stride_hops=8, smooth=3, refractory_ms=2000):
    """The firmware's model file: header, front-end parameters, the mel filterbank, the layers (BN folded)."""
    out = bytearray()
    out += b"KWS1"
    out += struct.pack("<IIIIII", 1, F.SAMPLE_RATE, F.FRAME, F.HOP, F.NUM_MEL, F.NUM_FRAMES)
    out += struct.pack("<fffI", F.LOG_OFFSET, F.NORM_RANGE, F.DC_POLE, F.NUM_BINS)
    out += struct.pack("<fIII", float(threshold), stride_hops, smooth, refractory_ms)
    sp = F.sparse_filterbank()
    for start, w in sp:
        out += struct.pack("<II", start, len(w))
        out += w.astype("<f4").tobytes()
    layers = []
    w, b = fold_bn(model.conv.weight, model.bn)
    layers.append(("conv", w, b, 2))
    for blk in model.blocks:
        dw, db = fold_bn(blk.dw.weight, blk.bn1)
        pw, pb = fold_bn(blk.pw.weight, blk.bn2)
        layers.append(("ds", dw, db, pw, pb, blk.dw.stride[0]))
    fw = model.fc.weight.detach().numpy().astype(np.float32)
    fb = model.fc.bias.detach().numpy().astype(np.float32)
    out += struct.pack("<I", len(layers) + 2)
    for lay in layers:
        if lay[0] == "conv":
            _, w, b, s = lay
            out += struct.pack("<IIIIII", 1, w.shape[1], w.shape[0], w.shape[2], w.shape[3], s)
            out += w.astype("<f4").tobytes() + b.astype("<f4").tobytes()
        else:
            _, dw, db, pw, pb, s = lay
            out += struct.pack("<IIIIII", 2, dw.shape[0], pw.shape[0], dw.shape[2], dw.shape[3], s)
            out += dw.astype("<f4").tobytes() + db.astype("<f4").tobytes()
            out += pw[:, :, 0, 0].astype("<f4").tobytes() + pb.astype("<f4").tobytes()
    out += struct.pack("<I", 3)                                   # global average pool
    out += struct.pack("<III", 4, fw.shape[1], fw.shape[0])       # dense
    out += fw.astype("<f4").tobytes() + fb.astype("<f4").tobytes()
    with open(path, "wb") as f:
        f.write(out)
    return len(out)


class Streamer:
    """The streaming detector in Python, the reference for the device: a frame per hop, a score every stride hops."""

    def __init__(self, model, stride_hops=8, smooth=3, threshold=0.5, refractory_ms=2000):
        import torch
        self.model = model.eval()
        self.torch = torch
        self.stride = stride_hops
        self.smooth = smooth
        self.threshold = threshold
        self.refractory = int(refractory_ms * F.SAMPLE_RATE / 1000 / F.HOP)

    def run(self, pcm):
        """(scores at hop indices, detections at hop indices) for a whole int16 recording."""
        feats = F.log_mel(pcm)
        scores, dets, hist = [], [], []
        last_det = -10 ** 9
        for h in range(F.NUM_FRAMES - 1, len(feats), 1):
            if (h + 1) % self.stride != 0:
                continue
            x = F.normalise(feats[h + 1 - F.NUM_FRAMES:h + 1])
            with self.torch.no_grad():
                p = float(self.torch.sigmoid(self.model(self.torch.from_numpy(x)[None, None])))
            hist.append(p)
            scores.append((h, p))
            if len(hist) >= self.smooth and np.mean(hist[-self.smooth:]) >= self.threshold and h - last_det > self.refractory:
                dets.append(h)
                last_det = h
        return scores, dets


def evaluate(model, ex, n, seed, device):
    import torch
    model.eval()
    ys, ps, kinds = [], [], []
    with torch.no_grad():
        for i in range(0, n, 128):
            batch = [ex.make(seed * 7919 + j) for j in range(i, min(n, i + 128))]
            x = torch.from_numpy(np.stack([b[0] for b in batch]))[:, None].to(device)
            p = torch.sigmoid(model(x)).cpu().numpy()
            ps += list(p)
            ys += [b[1] for b in batch]
            kinds += [b[2] for b in batch]
    ys, ps = np.array(ys), np.array(ps)
    kinds = np.array(kinds)
    lines = []
    for thr in (0.5, 0.7, 0.85, 0.95):
        pred = ps >= thr
        frr = 1 - np.mean(pred[ys == 1]) if np.any(ys == 1) else 0
        far = np.mean(pred[ys == 0]) if np.any(ys == 0) else 0
        by_kind = " ".join(f"{k}:{np.mean(pred[kinds == k]):.3f}" for k in ("partial", "neg", "noise") if np.any(kinds == k))
        lines.append(f"  thr {thr:.2f}: miss {frr:.3f}, false accept {far:.4f} ({by_kind})")
    acc = np.mean((ps >= 0.5) == (ys == 1))
    return acc, lines, (ys, ps, kinds)


def stream_eval(model, clips, ex, rng, threshold, stride, smooth, minutes_neg=20, n_pos=200):
    """Streaming: false accepts per hour on continuous negative audio, and the hit rate on embedded positives."""
    st = Streamer(model, stride, smooth, threshold)
    # Negative stream: validation negatives and backgrounds back to back at random levels
    n = int(minutes_neg * 60 * F.SAMPLE_RATE)
    sig = np.zeros(n, dtype=np.float32)
    pos = 0
    while pos < n:
        a = ex.clip(ex.neg[rng.integers(len(ex.neg))]) if rng.random() < 0.7 else ex.background(rng.integers(8000, 48000), rng) * 300
        a = a * (10 ** rng.uniform(math.log10(5.0), math.log10(3000.0)) / (np.abs(a).max() + 1e-6))
        e = min(n, pos + len(a))
        sig[pos:e] += a[:e - pos]
        pos = e + rng.integers(0, 8000)
    sig += coloured_noise(n, rng) * rng.uniform(0.5, 3.0) + 500
    pcm = np.clip(np.round(sig), -32768, 32767).astype(np.int16)
    _, dets = st.run(pcm)
    fa_per_hour = len(dets) / (minutes_neg / 60.0)
    # Positives: each in 3 s of background, must be detected within the window after it ends
    hits = 0
    for i in range(n_pos):
        a = ex.clip(ex.pos[rng.integers(len(ex.pos))])
        total = 3 * F.SAMPLE_RATE
        bg = ex.background(total, rng)
        snr = rng.uniform(5.0, 30.0)
        s = np.zeros(total, dtype=np.float32)
        start = rng.integers(8000, total - len(a) - 4000) if total - len(a) - 4000 > 8000 else 8000
        s[start:start + len(a)] += a
        s += bg * (rms(a) / (10 ** (snr / 20.0)))
        s = s * (10 ** rng.uniform(math.log10(10.0), math.log10(3000.0)) / (np.abs(s).max() + 1e-6)) + 600
        pcm = np.clip(np.round(s), -32768, 32767).astype(np.int16)
        _, d = st.run(pcm)
        hits += 1 if d else 0
    return fa_per_hour, hits / n_pos


def main():
    import torch
    from torch.utils.data import DataLoader
    ap = argparse.ArgumentParser()
    ap.add_argument("data")
    ap.add_argument("out")
    ap.add_argument("--epochs", type=int, default=30)
    ap.add_argument("--per-epoch", type=int, default=16000)
    ap.add_argument("--batch", type=int, default=64)
    ap.add_argument("--workers", type=int, default=8)
    ap.add_argument("--widths", default="16,24,32,32,48,48")
    ap.add_argument("--strides", default="1,2,1,2,1", help="the five blocks' strides; 2,1,2,1,1 halves the work (the device does ~1.5 M MACs in 140 ms)")
    ap.add_argument("--lr", type=float, default=2e-3)
    ap.add_argument("--bg", help="folders of background WAVs (music, the button's room noise), comma separated, searched recursively")
    ap.add_argument("--extra", help="device-domain clips from record_device.py (pos/, neg/)")
    ap.add_argument("--eval-only", help="skip training, evaluate and export this model.pt")
    ap.add_argument("--threshold", type=float, default=0.85)
    ap.add_argument("--stride", type=int, default=8)
    ap.add_argument("--smooth", type=int, default=3)
    ap.add_argument("--seed", type=int, default=1)
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    torch.manual_seed(args.seed)
    widths = [int(w) for w in args.widths.split(",")]
    strides = [int(x) for x in args.strides.split(",")]
    clips = Clips(args.data, args.bg, args.extra)
    print(f"clips: {len(clips.train_pos)} train pos, {len(clips.train_neg)} train neg, {len(clips.val_pos)} val pos, "
          f"{len(clips.val_neg)} val neg, {len(clips.bg)} backgrounds, {len(clips.extra_pos)}+{len(clips.extra_neg)} device clips")
    train_ex, val_ex = Examples(clips, True), Examples(clips, False)
    device = "cpu"
    model = build_model(widths, strides)
    params = sum(p.numel() for p in model.parameters())
    print(f"model widths {widths} strides {strides}: {params} parameters")
    report = [f"widths {widths}, strides {strides}, {params} parameters, window {F.NUM_FRAMES} frames x {F.NUM_MEL} mel"]

    if args.eval_only:
        model.load_state_dict(torch.load(args.eval_only, map_location="cpu"))
    else:
        opt = torch.optim.AdamW(model.parameters(), lr=args.lr, weight_decay=1e-4)
        steps = args.epochs * (args.per_epoch // args.batch)
        sched = torch.optim.lr_scheduler.OneCycleLR(opt, max_lr=args.lr, total_steps=steps, pct_start=0.15)
        # A false accept weighs more than a miss: the negatives' loss counts twice (pos_weight < 1)
        loss_fn = torch.nn.BCEWithLogitsLoss(pos_weight=torch.tensor(0.75))
        best = 0.0
        for epoch in range(args.epochs):
            t0 = time.time()
            model.train()
            ds = TorchSet(train_ex, args.per_epoch, args.seed * 100 + epoch)
            dl = DataLoader(ds, batch_size=args.batch, num_workers=args.workers, drop_last=True, collate_fn=collate)
            tot, nb = 0.0, 0
            for x, y in dl:
                opt.zero_grad()
                loss = loss_fn(model(x), y)
                loss.backward()
                opt.step()
                sched.step()
                tot += float(loss)
                nb += 1
            acc, lines, _ = evaluate(model, val_ex, 1024, 999, device)
            line = f"epoch {epoch + 1}/{args.epochs}: loss {tot / max(1, nb):.4f}, val acc {acc:.4f} ({time.time() - t0:.0f} s)"
            print(line)
            print("\n".join(lines))
            report.append(line)
            if acc >= best:
                best = acc
                torch.save(model.state_dict(), os.path.join(args.out, "model.pt"))
        model.load_state_dict(torch.load(os.path.join(args.out, "model.pt"), map_location="cpu"))

    # Final evaluation: windows, then streaming
    model.eval()
    acc, lines, _ = evaluate(model, val_ex, 6000, 4242, device)
    report.append(f"validation windows (held-out voices): acc {acc:.4f}")
    report += lines
    print("\n".join(report[-5:]))
    rng = np.random.default_rng(77)
    fa, hit = stream_eval(model, clips, val_ex, rng, args.threshold, args.stride, args.smooth)
    line = f"streaming (thr {args.threshold}, every {args.stride} hops, mean of {args.smooth}): {fa:.1f} false accepts/hour, hit rate {hit:.3f}"
    print(line)
    report.append(line)

    # Export the model file and test vectors
    size = export_kws(model, os.path.join(args.out, "wake_word.kws"), args.threshold, args.stride, args.smooth)
    report.append(f"wake_word.kws: {size} bytes")
    st = Streamer(model, args.stride, args.smooth, args.threshold)
    vec_rng = np.random.default_rng(5)
    for name, kind in (("pos", "pos"), ("neg", "neg"), ("noise", "noise")):
        total = 3 * F.SAMPLE_RATE
        if kind == "noise":
            s = val_ex.background(total, vec_rng) * 40 + 700
        else:
            a = val_ex.clip((val_ex.pos if kind == "pos" else val_ex.neg)[vec_rng.integers(len(val_ex.pos if kind == "pos" else val_ex.neg))])
            s = np.zeros(total, dtype=np.float32)
            start = 12000
            s[start:start + min(len(a), total - start)] += a[:total - start]
            s = s * (60.0 / (np.abs(s).max() + 1e-6)) + coloured_noise(total, vec_rng) * 1.5 + 700
        pcm = np.clip(np.round(s), -32768, 32767).astype(np.int16)
        sf.write(os.path.join(args.out, f"vec_{name}.wav"), pcm, F.SAMPLE_RATE, subtype="PCM_16")
        scores, dets = st.run(pcm)
        json.dump({"hops": [h for h, _ in scores], "scores": [round(p, 6) for _, p in scores], "detections": dets},
                  open(os.path.join(args.out, f"vec_{name}.json"), "w"))
        report.append(f"vec_{name}: {len(scores)} scores, max {max(p for _, p in scores):.4f}, detections {dets}")
    open(os.path.join(args.out, "report.txt"), "w", encoding="utf-8").write("\n".join(report) + "\n")
    print("\n".join(report[-4:]))


if __name__ == "__main__":
    main()
