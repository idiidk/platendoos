// beatthis: beat + downbeat tracking with "Beat This!" (Foerster, Schlueter, Widmer et al., ISMIR 2024,
// MIT, github.com/CPJKU/beat_this, checkpoint final0). The network runs through CoreML; the
// preprocessing (resample to 22.05 kHz, STFT, mel, log1p), the chunking/aggregation of
// inference.split_predict_aggregate and the "minimal" postprocessor are re-implemented here with
// Accelerate so that the output matches the Python reference. Self-contained, no rekordbox deps.
//
// Threading: Model::analyze is const and may be called concurrently (preprocessing runs in
// parallel; the CoreML predict calls are serialised by an internal mutex). Model is copyable
// (shared state).
#pragma once
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace beatthis {

struct Result {
    std::vector<double> beats, downbeats;   // seconds from the start of the audio
    std::vector<float> beatLogits, downLogits;  // 50 fps aggregated frame logits (20 ms steps)
};

// Constant-tempo grid fitted to a Result: beat k (k = 0,1,..) is at firstBeat + k * 60 / bpm; beat k
// is a downbeat iff k % 4 == downbeatIndex.
struct Grid {
    double bpm = 0;             // rounded to 0.01 BPM (rekordbox display)
    double bpmExact = 0;        // unrounded fitted BPM (for onset refinement without 0.01 BPM drift)
    double firstBeat = 0;       // in [0, 60/bpm)
    int downbeatIndex = 0;      // 0..3
    double confidence = 0;      // fraction of detected beats within 70 ms of the grid
    bool ok = false;
};

// 500 Hz (2 ms hop) zero-phase multi-band spectral flux + kick band level for millisecond beat alignment.
struct MultiBandFlux {
    int frames = 0;             // 500 fps frames (index f is centred at f / 500.0 s)
    std::vector<float> all;     // [frames] weighted 6-band percussive SuperFlux (kick + snare + attack click)
    std::vector<float> kick;    // [frames] low-band (30-260 Hz) SuperFlux
    std::vector<float> level;   // [frames] kick-band (<150 Hz) RMS energy per 2 ms (for kick-in bar / off-beat checks)
};

// Grid refined by stacking MultiBandFlux on Beat This!'s continuous beat + downbeat probabilities.
struct FluxGrid {
    bool ok = false;
    double bpm = 0;
    double firstBeat = 0;       // in [0, 60/bpm)
    int downbeatIndex = 0;      // 0..3
    double downbeatConf = 0;    // share of continuous downbeat probability on downbeatIndex
    double downVotes[4] = {0, 0, 0, 0};
    double wholeFrom = 0;       // unrounded fitted BPM when snapped to a whole BPM
    double shiftMs = 0;         // phase shift from Beat This!'s continuous phase onto the transients
    int clearSegments = 0;      // stacked segments used for tempo refinement
    bool onsetFit = false;
};

enum class ComputeUnits { CpuOnly = 0, CpuAndGpu = 1, All = 2, CpuAndNeuralEngine = 3 };

// Optional intermediate data / timings, filled by Model::analyze when requested.
struct Debug {
    std::vector<float> mel;                 // [frames][128]
    int frames = 0;
    std::vector<float> beatLogits, downLogits;   // [frames] aggregated over the whole track
    double resampleMs = 0, melMs = 0, inferMs = 0, postMs = 0;
    int chunks = 0;
};

class Model {
public:
    // path: compiled model directory (.mlmodelc).
    bool load(const std::string& mlmodelcPath, std::string* err = nullptr,
              ComputeUnits units = ComputeUnits::CpuAndGpu);
    bool loaded() const { return impl_ != nullptr; }
    // Where it runs, for the log: "Core ML" (Apple Silicon), "Core ML, CPU" / "Core ML, GPU, 0.12 s a chunk" (Intel
    // Macs), or ONNX Runtime's "CPU" / "GPU (DirectML)" / "CPU (no GPU: ...)".
    std::string device() const;
    // Windows and Intel Macs (always false on Apple Silicon): the network is too slow here to make a DJ wait for it:
    // it runs on the CPU, or on a GPU that needed over a second for one chunk (30 s of audio) when it was loaded.
    bool slow() const;
    // mono: audio at sampleRate (any rate; resampled to 22.05 kHz internally). Needs > 1 s of audio,
    // otherwise returns an empty Result.
    Result analyze(const float* mono, size_t n, double sampleRate, Debug* dbg = nullptr) const;
    // Run the network on a precomputed log-mel spectrogram [frames][128] (testing).
    Result analyzeMel(const float* mel, int frames, Debug* dbg = nullptr) const;
    struct Impl;   // opaque
    std::shared_ptr<Impl> impl() const { return impl_; }
private:
    std::shared_ptr<Impl> impl_;
};

// Incremental chunk-streaming Beat This! session: processes each 30 s chunk on the GPU as audio arrives during
// rekordbox's audio pass, supports a provisional partialResult() (e.g. after 60 s for an early deck grid),
// and finishes with only the final tail chunk left at EOF.
class StreamSession {
public:
    StreamSession(const Model& model, double sampleRate);
    ~StreamSession();
    // Append mono float samples ([-1, 1]) and predict any newly complete 30 s chunks.
    // Returns total chunks predicted so far.
    int pushAudio(const float* mono, size_t n);
    // Total samples pushed so far and chunks predicted so far.
    size_t samples() const { return audio_.size(); }
    int chunksDone() const { return (int)chunks_.size(); }
    const std::vector<float>& audio() const { return audio_; }
    double sampleRate() const { return sampleRate_; }
    // Provisional Result built from chunks predicted so far (empty if chunksDone() == 0).
    Result partialResult() const;
    // Predicts any remaining interior chunks plus the avoid_short_end tail chunk and returns the final Result.
    Result finish();

private:
    struct ChunkOut { long start = 0; int len = 0; std::vector<float> beat, down; };
    bool predictWindow(long start, int totalFrames, bool isTail, ChunkOut* out) const;
    std::shared_ptr<Model::Impl> impl_;
    double sampleRate_ = 0;
    long inR_ = 0, P_ = 1, L_ = 1;
    int cs_ = 1500, halfW_ = 192;
    std::vector<float> audio_;
    std::vector<ChunkOut> chunks_;
    long nextStart_ = -6;
    bool failed_ = false;
};

// Building blocks (exposed for validation).
std::vector<float> resampleTo22k(const float* x, size_t n, double sampleRate);
// The same filter to any rate (autocue's style detection: 16 kHz).
std::vector<float> resample(const float* x, size_t n, double sampleRate, long outRate);
// Resample only output sample indices [outStart, outStart + outCount); bit-identical to slicing resample().
std::vector<float> resampleRange(const float* x, size_t n, double sampleRate, long outRate, size_t outStart, size_t outCount);
// x at 22050 Hz -> log1p(1000*mel) [frames][128], frames = 1 + n / 441 (torchaudio center=True).
std::vector<float> logMel(const float* x22k, size_t n, int* frames);
// minimal postprocessor on aggregated frame logits (50 fps).
Result postprocess(const float* beat, const float* down, int frames);

Grid fitGrid(const Result& r, double minBpm = 70, double maxBpm = 200);

// Zero-phase 500 fps multi-band spectral flux (safe to run on CPU concurrently with Model::analyze on GPU).
MultiBandFlux computeFlux(const float* mono, size_t n, double sampleRate);

// Refine a candidate tempo + Beat This! logits onto the audio's percussive transients via phase-folded stacking.
FluxGrid refineGridWithFlux(const Result& r, const MultiBandFlux& flux, double bpm, double duration);

}  // namespace beatthis
