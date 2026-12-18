// keycnn: musical key recognition with OpenKeyScan 3 (github.com/rekordcloud/openkeyscan-analyzer, MIT), a CNN of
// Korzeniowski & Widmer's design ("Genre-Agnostic Key Classification with Convolutional Neural Networks", ISMIR
// 2018): librosa's constant-Q transform (105 bins, 24 per octave from 65 Hz, 5 frames a second), log1p, a network 64
// maps wide. The model file is openkeyscan.bin, exported by tools/models/export_openkeyscan.py. GiantSteps: 71.4%.
#pragma once
#include <string>
#include <vector>

namespace keycnn {

// rekordbox's key code order (predict's output):
// 0 A, 1 Bb, 2 B, 3 C, 4 Db, 5 D, 6 Eb, 7 E, 8 F, 9 F#, 10 G, 11 Ab (major), 12..23 the same minor.
extern const char* const kKeyNames[24];

class Model {
public:
    bool load(const std::string& path, std::string* error = nullptr);
    bool loaded() const { return !layers_.empty(); }
    // mono: audio in [-1, 1] at sampleRate (resampled to 44.1 kHz internally). Returns 24 class
    // probabilities (empty if the audio is too short).
    std::vector<float> predict(const float* mono, size_t n, double sampleRate) const;

private:
    std::vector<float> cqtInput(const float* x0, size_t n0, int* T, int* F) const;

    struct Layer {
        int type = 0;                   // 1 pad, 2 conv, 3 batchnorm(+elu), 4 maxpool 2x2, 5 average
        int pad = 0;
        int ci = 0, co = 0, kh = 0, kw = 0;
        std::vector<float> w;           // conv: [(a*kw+b)*ci + c][co]
        std::vector<float> scale, shift;
        bool elu = false;
    };
    // The constant-Q transform as librosa computes it.
    struct CqtBin {
        int halvings = 0, nfft = 0;     // the signal halved this often, and the STFT's size there
        std::vector<int> k;             // the filter's spectrum bins
        std::vector<float> re, im;      // and its coefficients there
    };
    int hop_ = 0, drop_ = 0;
    std::vector<float> halfband_;       // the lowpass of a halving
    std::vector<float> halfbandScaled_; // halfband_ * sqrt(2) (avoids a separate scaling pass per octave)
    std::vector<CqtBin> bins_;          // low to high
    int classes_[24] = {};              // the rekordbox key code of each network output
#ifdef KEYCNN_SERIAL
    bool parallel_ = false;
#else
    bool parallel_ = true;              // the convolutions on several threads
#endif
    std::vector<Layer> layers_;
};

}  // namespace keycnn
