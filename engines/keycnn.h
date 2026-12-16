// keycnn: musical key recognition with the CNN of Korzeniowski & Widmer, "Genre-Agnostic Key
// Classification with Convolutional Neural Networks" (ISMIR 2018). Two models of that design run here, each with
// the spectrogram it was trained on (the model file says which):
//  - OpenKeyScan 3 (github.com/rekordcloud/openkeyscan-analyzer, MIT; openkeyscan.bin, exported by
//    tools/models/export_openkeyscan.py): librosa's constant-Q transform (105 bins, 24 per octave from 65 Hz, 5 frames
//    a second), log1p, a network 64 maps wide. What betterkey uses: right more often (GiantSteps: 71.4% vs 67.5%).
//  - madmom 0.16.1's (features/key.py, models/key/2018/key_cnn.pkl; keycnn.bin, exported by
//    tools/models/export_keycnn.py): a log filterbank on an STFT, 20 maps wide; matches madmom's output to ~1e-7.
//    Its model files are licensed CC BY-NC-SA 4.0 (non-commercial use).
#pragma once
#include <string>
#include <vector>

namespace keycnn {

// Class order as madmom's KEY_LABELS, which is also rekordbox's key code order:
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
    std::vector<float> madmomInput(const std::vector<float>& x, int* T, int* F) const;
    std::vector<float> cqtInput(const std::vector<float>& x, int* T, int* F) const;

    struct Layer {
        int type = 0;                   // 1 pad, 2 conv, 3 batchnorm(+elu), 4 maxpool 2x2, 5 average
        int pad = 0;
        int ci = 0, co = 0, kh = 0, kw = 0;
        std::vector<float> w;           // conv: [(a*kw+b)*ci + c][co]
        std::vector<float> scale, shift;
        bool elu = false;
    };
    // madmom: the log filterbank.
    int bands_ = 0, binLo_ = 0, binHi_ = 0;
    std::vector<float> filterbank_;     // [(bin - binLo) * bands + band]
    // OpenKeyScan: the constant-Q transform as librosa computes it.
    struct CqtBin {
        int halvings = 0, nfft = 0;     // the signal halved this often, and the STFT's size there
        std::vector<int> k;             // the filter's spectrum bins
        std::vector<float> re, im;      // and its coefficients there
    };
    bool cqt_ = false;
    int hop_ = 0, drop_ = 0;
    std::vector<float> halfband_;       // the lowpass of a halving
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
