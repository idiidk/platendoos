"""Exports OpenKeyScan 3 (github.com/rekordcloud/openkeyscan-analyzer, checkpoints/openkeyscan3.pt, MIT) and the
constant-Q transform it reads to models/openkeyscan.bin for engines/keycnn.cpp. Needs a Python with torch, numpy,
scipy and librosa 0.11 (the version OpenKeyScan's analyzer pins):
    python tools/models/export_openkeyscan.py path/to/openkeyscan3.pt models/openkeyscan.bin

The analyzer computes librosa.cqt(y, sr=44100, hop_length=8820, n_bins=105, bins_per_octave=24, fmin=65), takes
log1p(|C|), drops the last two frames and runs the network on [105 bins][frames]. librosa's cqt works octave by
octave, from the top: the octave's filters (in the frequency domain, sparsified) applied to an STFT of the signal
with the octave's FFT size, then the signal resampled to half the rate while the hop stays even. The filters are
taken from librosa itself here, so the engine only does the STFTs, the sparse products and the halvings.

Format (little endian): "RBKQ", int rate, hop, bins, dropFrames, int taps, float halfband[taps] (the filter for
each halving), then per bin (low to high): int halvings, nfft, nnz, then nnz x (int k, float re, float im) (the
filter's spectrum bins, librosa's scaling and 1/sqrt(length) folded in); int classes[24] (the rekordbox key code of
each network output); then the layers as in keycnn.bin (see export_keycnn.py): int nLayers, per layer an int type:
1 pad (int width), 2 conv (int ci, co, kh, kw, float w[ci][co][kh][kw]: kh along time, kw along bins, for
correlation), 3 batchnorm (int c, elu, float scale[c], shift[c]), 4 maxpool 2x2, 5 average over time and frequency.
"""
import struct
import sys

import librosa
import librosa.core.constantq as cq
import numpy as np
import scipy.signal
import torch
from librosa import filters

RATE, HOP, BINS, BPO, FMIN, DROP = 44100, 8820, 105, 24, 65.0, 2

# The network's classes are Camelot numbers (0-11 = 1A-12A, the minor keys; 12-23 = 1B-12B); rekordbox's key codes
# (engines/keycnn.h) are 0 A, 1 Bb, 2 B, 3 C, 4 Db, 5 D, 6 Eb, 7 E, 8 F, 9 F#, 10 G, 11 Ab, then 12-23 the same
# roots minor.
CAMELOT_MINOR = ['Ab', 'Eb', 'Bb', 'F', 'C', 'G', 'D', 'A', 'E', 'B', 'F#', 'Db']   # 1A .. 12A
CAMELOT_MAJOR = ['B', 'F#', 'Db', 'Ab', 'Eb', 'Bb', 'F', 'C', 'G', 'D', 'A', 'E']   # 1B .. 12B
ROOTS = ['A', 'Bb', 'B', 'C', 'Db', 'D', 'Eb', 'E', 'F', 'F#', 'G', 'Ab']


def classes():
    return [ROOTS.index(r) + 12 for r in CAMELOT_MINOR] + [ROOTS.index(r) for r in CAMELOT_MAJOR]


def halfband():
    # Lowpass for a halving. Only bins below 1.4 kHz are read, so this needs to be flat there and to keep what
    # would fold onto them out (librosa uses soxr's HQ resampler; both agree to ~1e-4 where the filters look).
    return scipy.signal.firwin(63, 0.45, window=('kaiser', 9.0)).astype('<f4')


def cqt_bins():
    """Per bin: (halvings, nfft, [(k, coefficient)]) as librosa.vqt (gamma 0, the defaults) computes them."""
    n_octaves = int(np.ceil(BINS / BPO))
    freqs = librosa.interval_frequencies(n_bins=BINS, fmin=FMIN, intervals='equal', bins_per_octave=BPO, sort=True)
    alpha = filters._relative_bandwidth(freqs=freqs)
    lengths, cutoff = filters.wavelet_lengths(freqs=freqs, sr=RATE, window='hann', filter_scale=1, gamma=0, alpha=alpha)
    assert cq.__dict__['__early_downsample_count'](RATE / 2, cutoff, HOP, n_octaves) == 0
    out = [None] * BINS
    sr, hop, halvings, end = float(RATE), HOP, 0, BINS
    for i in range(n_octaves):
        sl = slice(-BPO, None) if i == 0 else slice(-BPO * (i + 1), -BPO * i)
        idx = np.arange(BINS)[sl]
        fft_basis, n_fft, _ = cq.__dict__['__vqt_filter_fft'](sr, freqs[sl], 1, 1, 0.01, window='hann', gamma=0,
                                                              dtype=np.complex64, alpha=alpha[sl])
        fft_basis = fft_basis.toarray() * np.sqrt(RATE / sr)
        for row, b in enumerate(idx):
            nz = np.nonzero(fft_basis[row])[0]
            out[b] = (halvings, n_fft, [(int(k), fft_basis[row, k] / np.sqrt(lengths[b])) for k in nz])
        if hop % 2 == 0:
            hop //= 2
            sr /= 2
            halvings += 1
    assert all(o is not None for o in out)
    return out


def layers(state):
    out = []
    names = ['conv%d' % i for i in range(1, 10)]
    for i, n in enumerate(names):
        w = state[n + '.conv.weight'].numpy()          # [co][ci][kF][kT]
        k = w.shape[2]
        if k > 1:
            out.append(struct.pack('<2i', 1, k // 2))  # padding='same'
        w = np.ascontiguousarray(w.transpose(1, 0, 3, 2))  # -> [ci][co][kT][kF]
        out.append(struct.pack('<5i', 2, *w.shape) + w.astype('<f4').tobytes())
        g, b = state[n + '.bn.weight'].numpy(), state[n + '.bn.bias'].numpy()
        m, v = state[n + '.bn.running_mean'].numpy(), state[n + '.bn.running_var'].numpy()
        scale = g / np.sqrt(v + 1e-5)
        out.append(struct.pack('<3i', 3, len(scale), 1) + scale.astype('<f4').tobytes() + (b - m * scale).astype('<f4').tobytes())
        if n in ('conv2', 'conv4', 'conv6'):
            out.append(struct.pack('<i', 4))
    out.append(struct.pack('<i', 5))
    return out


def main(checkpoint, path):
    state = torch.load(checkpoint, map_location='cpu', weights_only=True)
    f = open(path, 'wb')
    h = halfband()
    f.write(b'RBKQ' + struct.pack('<5i', RATE, HOP, BINS, DROP, len(h)) + h.tobytes())
    for halvings, n_fft, nz in cqt_bins():
        f.write(struct.pack('<3i', halvings, n_fft, len(nz)))
        for k, c in nz:
            f.write(struct.pack('<i2f', k, float(np.real(c)), float(np.imag(c))))
    f.write(struct.pack('<24i', *classes()))
    ls = layers(state)
    f.write(struct.pack('<i', len(ls)) + b''.join(ls))


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
