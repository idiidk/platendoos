// stemcodec_mac.mm: the Apple side of stemcodec.h: AAC through AudioToolbox's AudioConverter, and LZFSE
// through libcompression. A Windows backend (Media Foundation AAC, another lossless packer) implements the same
// stemcodec::backend functions; note an LZFSE chunk (RBS2) can only be read by a backend that has LZFSE.
#include "stemcodec.h"
#include <AudioToolbox/AudioToolbox.h>
#include <compression.h>
#include <Foundation/Foundation.h>
#include <algorithm>

namespace stemcodec::backend {

bool lzfseEncode(const uint8_t* src, size_t n, std::vector<uint8_t>& out) {
    out.resize(n + 4096);
    out.resize(compression_encode_buffer(out.data(), out.size(), src, n, nullptr, COMPRESSION_LZFSE));
    return !out.empty();
}
bool lzfseDecode(const uint8_t* src, size_t n, uint8_t* dst, size_t dstLen) {
    return compression_decode_buffer(dst, dstLen, src, n, nullptr, COMPRESSION_LZFSE) == dstLen;
}

namespace {

AudioStreamBasicDescription pcmFormat() {
    AudioStreamBasicDescription f = {};
    f.mSampleRate = 44100, f.mFormatID = kAudioFormatLinearPCM;
    f.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    f.mChannelsPerFrame = 2, f.mBitsPerChannel = 32, f.mBytesPerFrame = 8, f.mFramesPerPacket = 1, f.mBytesPerPacket = 8;
    return f;
}
AudioStreamBasicDescription aacFormat() {
    AudioStreamBasicDescription f = {};
    f.mSampleRate = 44100, f.mFormatID = kAudioFormatMPEG4AAC, f.mFormatFlags = kMPEG4Object_AAC_LC;
    f.mChannelsPerFrame = 2, f.mFramesPerPacket = 1024;
    return f;
}

constexpr int kEdge = 2048;  // see aacEncode
struct EncIn { const float* data; UInt32 frames; bool given; };
OSStatus encFeed(AudioConverterRef, UInt32* packets, AudioBufferList* io, AudioStreamPacketDescription**, void* user) {
    EncIn* s = (EncIn*)user;
    if (s->given) return *packets = 0, noErr;  // end of input: the converter flushes its tail
    s->given = true;
    *packets = s->frames;
    io->mNumberBuffers = 1;
    io->mBuffers[0].mNumberChannels = 2;
    io->mBuffers[0].mDataByteSize = s->frames * 8;
    io->mBuffers[0].mData = (void*)s->data;
    return noErr;
}

struct TlsEnc {
    AudioConverterRef conv = nullptr;
    int kbps = 0;
    uint32_t prime = 0;
    uint32_t cookieLen = 0;
    uint8_t cookie[64] = {};
    UInt32 maxPacket = 8192;
    std::vector<float> il;
    std::vector<uint8_t> buf;
    std::vector<AudioStreamPacketDescription> pd;
    ~TlsEnc() {
        if (conv) AudioConverterDispose(conv);
    }
    void dispose() {
        if (conv) {
            AudioConverterDispose(conv);
            conv = nullptr;
        }
        kbps = 0;
    }
};

}  // namespace

// One stereo stem (planar l, r, scaled already) as AAC packets.
bool aacEncode(const float* l, const float* r, int samples, int kbps, AacStream& out) {
    if (samples <= 0) return false;
    // The chunk is cut from the middle of a track, so a start from silence would spread quantisation noise over its
    // first frames. Both ends are extended with an odd reflection (continuous in level and slope), kEdge samples
    // each; the decoder drops the extension (prime = encoder delay + kEdge).
    static thread_local TlsEnc tls;
    tls.il.resize((size_t)(samples + 2 * kEdge) * 2);
    auto at = [&](int i, int c) { return c ? r[i] : l[i]; };
    for (int c = 0; c < 2; c++) {
        for (int i = 0; i < samples; i++) tls.il[2 * (i + kEdge) + c] = at(i, c);
        for (int k = 1; k <= kEdge; k++) {
            int a = std::min(k, samples - 1);
            tls.il[2 * (kEdge - k) + c] = 2 * at(0, c) - at(a, c);
            tls.il[2 * (kEdge + samples - 1 + k) + c] = 2 * at(samples - 1, c) - at(samples - 1 - a, c);
        }
    }
    if (tls.conv && tls.kbps == kbps) {
        if (AudioConverterReset(tls.conv) != noErr) tls.dispose();
    } else {
        tls.dispose();
    }
    if (!tls.conv) {
        AudioStreamBasicDescription in = pcmFormat(), dst = aacFormat();
        if (AudioConverterNew(&in, &dst, &tls.conv) != noErr) return false;
        UInt32 br = (UInt32)kbps * 1000, q = kAudioConverterQuality_Max;
        AudioConverterSetProperty(tls.conv, kAudioConverterEncodeBitRate, sizeof br, &br);
        AudioConverterSetProperty(tls.conv, kAudioConverterCodecQuality, sizeof q, &q);
        AudioConverterPrimeInfo pi = {};
        UInt32 sz = sizeof pi;
        AudioConverterGetProperty(tls.conv, kAudioConverterPrimeInfo, &sz, &pi);
        tls.prime = pi.leadingFrames + kEdge;
        sz = sizeof tls.cookie;
        if (AudioConverterGetProperty(tls.conv, kAudioConverterCompressionMagicCookie, &sz, tls.cookie) != noErr)
            tls.cookieLen = 0;
        else
            tls.cookieLen = sz;
        UInt32 maxPacket = 0;
        sz = sizeof maxPacket;
        AudioConverterGetProperty(tls.conv, kAudioConverterPropertyMaximumOutputPacketSize, &sz, &maxPacket);
        tls.maxPacket = (!maxPacket || maxPacket > 65535) ? 8192 : maxPacket;
        tls.kbps = kbps;
    }
    out.sizes.clear();
    out.bytes.clear();
    out.prime = tls.prime;
    out.cookieLen = tls.cookieLen;
    if (tls.cookieLen) memcpy(out.cookie, tls.cookie, tls.cookieLen);
    EncIn feed = {tls.il.data(), (UInt32)(samples + 2 * kEdge), false};
    const UInt32 batch = 32;
    tls.buf.resize((size_t)batch * tls.maxPacket);
    tls.pd.resize(batch);
    bool ok = true;
    for (;;) {
        AudioBufferList bl;
        bl.mNumberBuffers = 1;
        bl.mBuffers[0] = {2, (UInt32)tls.buf.size(), tls.buf.data()};
        UInt32 packets = batch;
        OSStatus st = AudioConverterFillComplexBuffer(tls.conv, encFeed, &feed, &packets, &bl, tls.pd.data());
        for (UInt32 p = 0; p < packets; p++) {
            if (tls.pd[p].mDataByteSize > 65535) ok = false;
            out.sizes.push_back((uint16_t)tls.pd[p].mDataByteSize);
            const uint8_t* b = tls.buf.data() + tls.pd[p].mStartOffset;
            out.bytes.insert(out.bytes.end(), b, b + tls.pd[p].mDataByteSize);
        }
        if (st != noErr || packets == 0) break;
    }
    bool good = ok && !out.sizes.empty() && (size_t)out.sizes.size() * 1024 >= (size_t)out.prime + samples;
    if (!good) tls.dispose();
    return good;
}

namespace {

struct DecIn { const uint8_t* data; UInt32 bytes; AudioStreamPacketDescription* pd; UInt32 packets; bool given; };
OSStatus decFeed(AudioConverterRef, UInt32* packets, AudioBufferList* io, AudioStreamPacketDescription** pdOut, void* user) {
    DecIn* s = (DecIn*)user;
    if (s->given) return *packets = 0, noErr;
    s->given = true;
    *packets = s->packets;
    io->mNumberBuffers = 1;
    io->mBuffers[0].mNumberChannels = 0;
    io->mBuffers[0].mDataByteSize = s->bytes;
    io->mBuffers[0].mData = (void*)s->data;
    if (pdOut) *pdOut = s->pd;
    return noErr;
}

struct TlsDec {
    AudioConverterRef conv = nullptr;
    uint32_t cookieLen = 0;
    uint8_t cookie[64] = {};
    std::vector<AudioStreamPacketDescription> pd;
    std::vector<float> pcm;
    ~TlsDec() {
        if (conv) AudioConverterDispose(conv);
    }
    void dispose() {
        if (conv) {
            AudioConverterDispose(conv);
            conv = nullptr;
        }
        cookieLen = 0;
    }
};

}  // namespace

// Exactly `samples` frames of one stem, times the stem's scale, into l and r.
bool aacDecode(const uint8_t* cookie, uint32_t cookieLen, uint32_t prime, int samples, const uint16_t* sizes,
               const uint8_t* data, size_t dataLen, int packets, float scale, float* l, float* r) {
    if (samples <= 0 || packets <= 0 || cookieLen > 64) return false;
    static thread_local TlsDec tls;
    tls.pd.resize((size_t)packets);
    size_t off = 0;
    for (int p = 0; p < packets; p++) {
        tls.pd[p] = {(SInt64)off, 0, sizes[p]};
        off += sizes[p];
    }
    if (off > dataLen || (size_t)packets * 1024 < (size_t)prime + samples) return false;
    bool cookieMatch = tls.conv && tls.cookieLen == cookieLen && (cookieLen == 0 || memcmp(tls.cookie, cookie, cookieLen) == 0);
    if (cookieMatch) {
        if (AudioConverterReset(tls.conv) != noErr) tls.dispose();
    } else {
        tls.dispose();
    }
    if (!tls.conv) {
        AudioStreamBasicDescription src = aacFormat(), out = pcmFormat();
        if (AudioConverterNew(&src, &out, &tls.conv) != noErr) return false;
        if (cookieLen) {
            AudioConverterSetProperty(tls.conv, kAudioConverterDecompressionMagicCookie, cookieLen, cookie);
            memcpy(tls.cookie, cookie, cookieLen);
        }
        tls.cookieLen = cookieLen;
    }
    UInt32 want = prime + samples;
    tls.pcm.resize((size_t)want * 2);
    DecIn feed = {data, (UInt32)off, tls.pd.data(), (UInt32)packets, false};
    AudioBufferList bl;
    bl.mNumberBuffers = 1;
    bl.mBuffers[0] = {2, want * 8, tls.pcm.data()};
    UInt32 frames = want;
    OSStatus st = AudioConverterFillComplexBuffer(tls.conv, decFeed, &feed, &frames, &bl, nullptr);
    if ((st != noErr && st != 1) || frames < want) {
        tls.dispose();
        return false;
    }
    const float* p = tls.pcm.data() + (size_t)prime * 2;
    for (int i = 0; i < samples; i++) l[i] = p[2 * i] * scale, r[i] = p[2 * i + 1] * scale;
    return true;
}

}  // namespace stemcodec::backend
