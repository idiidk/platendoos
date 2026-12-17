// HTDemucs on CoreML (the backend of betterstems.cpp, see betterstems_backend.h).
#import <CoreML/CoreML.h>
#import <Foundation/Foundation.h>
#include <sys/stat.h>
#include <algorithm>
#include <atomic>
#include <string>
#include <vector>
#include "betterstems_backend.h"
#include "../core/rbmod.h"

using namespace rbm;

namespace betterstems_backend {

namespace {
MLModel* g_model;

NSString* packagePath() {
    return [NSString stringWithUTF8String:(plat::configDir() + "/htdemucs.mlpackage").c_str()];
}

MLMultiArray* array(void* data, NSArray<NSNumber*>* shape) {
    NSMutableArray<NSNumber*>* strides = [NSMutableArray arrayWithCapacity:shape.count];
    long s = 1;
    for (NSInteger i = shape.count - 1; i >= 0; i--) {
        [strides insertObject:@(s) atIndex:0];
        s *= shape[i].longValue;
    }
    return [[MLMultiArray alloc] initWithDataPointer:data shape:shape dataType:MLMultiArrayDataTypeFloat32 strides:strides
                                         deallocator:nil error:nil];
}

// The values of an output as contiguous floats, whatever its type and (GPU-padded) strides.
// Reuses out's existing capacity when pre-allocated by the caller.
bool floats(MLMultiArray* a, size_t count, std::vector<float>& out) {
    if (!a || (size_t)a.count != count) return false;
    out.resize(count);
    NSInteger dims = a.shape.count;
    if (dims <= 0 || dims > 8) return false;
    NSInteger last = a.shape[dims - 1].integerValue;
    if (last <= 0) return false;
    NSInteger rows = (NSInteger)count / last;
    NSInteger shape[8], strides[8];
    bool contiguous = true;
    NSInteger expectedStride = 1;
    for (NSInteger d = dims - 1; d >= 0; d--) {
        shape[d] = a.shape[d].integerValue;
        strides[d] = a.strides[d].integerValue;
        if (strides[d] != expectedStride) contiguous = false;
        expectedStride *= shape[d];
    }
    bool half = a.dataType == MLMultiArrayDataTypeFloat16;
    if (!half && a.dataType != MLMultiArrayDataTypeFloat32) return false;
    NSInteger lastStride = strides[dims - 1];
    float* dstBase = out.data();
    const NSInteger* shapePtr = shape;
    const NSInteger* stridesPtr = strides;
    std::atomic<bool> ok{true};
    std::atomic<bool>* okPtr = &ok;
    [a getBytesWithHandler:^(const void* bytes, NSInteger size) {
        if (contiguous) {
            if ((NSInteger)count * (half ? 2 : 4) > size) {
                okPtr->store(false, std::memory_order_relaxed);
                return;
            }
            if (!half) {
                memcpy(dstBase, bytes, count * sizeof(float));
            } else {
                const _Float16* src = (const _Float16*)bytes;
                const size_t kChunk = 262144;
                size_t nb = (count + kChunk - 1) / kChunk;
                plat::parallelFor(nb, [&](size_t bi) {
                    size_t i0 = bi * kChunk, i1 = std::min(count, i0 + kChunk);
                    for (size_t i = i0; i < i1; i++) dstBase[i] = (float)src[i];
                });
            }
            return;
        }
        auto doRows = [&](NSInteger r0, NSInteger r1) {
            for (NSInteger row = r0; row < r1; row++) {
                NSInteger offset = 0, rest = row;  // the row's element offset: its index over all but the last dimension
                for (NSInteger d = dims - 2; d >= 0; d--) offset += (rest % shapePtr[d]) * stridesPtr[d], rest /= shapePtr[d];
                if ((offset + (last - 1) * lastStride + 1) * (half ? 2 : 4) > size) {
                    okPtr->store(false, std::memory_order_relaxed);
                    return;
                }
                float* o = dstBase + (size_t)row * last;
                if (lastStride == 1) {
                    if (!half) {
                        memcpy(o, (const float*)bytes + offset, (size_t)last * sizeof(float));
                    } else {
                        const _Float16* src = (const _Float16*)bytes + offset;
                        for (NSInteger i = 0; i < last; i++) o[i] = (float)src[i];
                    }
                } else if (half) {
                    const _Float16* src = (const _Float16*)bytes + offset;
                    for (NSInteger i = 0; i < last; i++) o[i] = (float)src[i * lastStride];
                } else {
                    const float* src = (const float*)bytes + offset;
                    for (NSInteger i = 0; i < last; i++) o[i] = src[i * lastStride];
                }
            }
        };
        if (count >= 262144 && rows >= 64) {
            const NSInteger kRowChunk = std::max<NSInteger>(64, rows / 8);
            size_t nb = (size_t)((rows + kRowChunk - 1) / kRowChunk);
            plat::parallelFor(nb, [&](size_t bi) {
                NSInteger r0 = (NSInteger)bi * kRowChunk;
                NSInteger r1 = std::min(rows, r0 + kRowChunk);
                doRows(r0, r1);
            });
        } else {
            doRows(0, rows);
        }
    }];
    return ok.load(std::memory_order_relaxed);
}
}  // namespace

// Either place load() reads: the compiled model in the app (every install by the patcher or build.sh) or the package
// in Application Support (a development setup). Only the package was looked for until 0.6.1, so an app the patcher
// made said "no model" and left the stems to rekordbox's engine.
bool installed() {
    NSFileManager* fm = NSFileManager.defaultManager;
    return [fm fileExistsAtPath:[NSString stringWithUTF8String:(plat::resourcesDir() + "/htdemucs.mlmodelc").c_str()]] ||
           [fm fileExistsAtPath:packagePath()];
}

// The model compiled into the app (models/htdemucs.mlmodelc -> Contents/Resources/rbmods), so a copied app is
// complete; else the package in Application Support, compiled once (to ~/Library/Caches/rekordbox-mods/htdemucs.mlmodelc).
// Both give the same version (the weights' size), so stems already cached stay valid.
bool load(std::string* version) {
    @autoreleasepool {
#if RBM_MAC_X86
        // An Intel Mac, as Windows (betterstems_ort.cpp): HTDemucs only on a GPU that is fast enough (betterstems.cpp
        // times it); with gpu=0 rekordbox's own engine separates, unless betterstems_slow=1.
        bool gpu = setting("gpu").integer() != 0;
        if (!gpu && !setting("betterstems_slow").integer()) {
            logf("betterstems: gpu=0, and HTDemucs is slow on the CPU: rekordbox's own engine separates "
                 "(betterstems_slow=1 for HTDemucs anyway)");
            return false;
        }
#endif
        NSFileManager* fm = NSFileManager.defaultManager;
        NSError* err = nil;
        NSString* compiled = [NSString stringWithUTF8String:(plat::resourcesDir() + "/htdemucs.mlmodelc").c_str()];
        if (![fm fileExistsAtPath:compiled]) compiled = nil;
        NSString* weights = [compiled stringByAppendingPathComponent:@"weights/weight.bin"];
        if (!compiled) {
            NSString* pkg = packagePath();
            weights = [pkg stringByAppendingPathComponent:@"Data/com.apple.CoreML/weights/weight.bin"];
            compiled = [NSString stringWithUTF8String:(plat::cacheDir() + "/htdemucs.mlmodelc").c_str()];
            NSDate* pkgDate = [fm attributesOfItemAtPath:pkg error:nil].fileModificationDate;
            if (!pkgDate) return false;
            NSDate* compiledDate = [fm attributesOfItemAtPath:compiled error:nil].fileModificationDate;
            if (!compiledDate || [compiledDate compare:pkgDate] == NSOrderedAscending) {
                double t = now();
                NSURL* tmp = [MLModel compileModelAtURL:[NSURL fileURLWithPath:pkg] error:&err];
                if (!tmp) {
                    logf("betterstems: compiling the model failed: %s", err.localizedDescription.UTF8String);
                    return false;
                }
                [fm createDirectoryAtPath:compiled.stringByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil];
                [fm removeItemAtPath:compiled error:nil];
                [fm moveItemAtURL:tmp toURL:[NSURL fileURLWithPath:compiled] error:nil];
                logf("betterstems: compiled the model in %.1f s", now() - t);
            }
        }
        MLModelConfiguration* cfg = [MLModelConfiguration new];
        cfg.computeUnits = MLComputeUnitsCPUAndGPU;  // the Neural Engine can't compile it
#if RBM_MAC_X86
        if (!gpu) cfg.computeUnits = MLComputeUnitsCPUOnly;
#endif
        double t = now();
        MLModel* m = [MLModel modelWithContentsOfURL:[NSURL fileURLWithPath:compiled] configuration:cfg error:&err];
        if (!m) {
            logf("betterstems: loading the model failed: %s", err.localizedDescription.UTF8String);
            return false;
        }
        struct stat st = {};
        stat(weights.fileSystemRepresentation, &st);
        *version = "htdemucs-" + std::to_string((long long)st.st_size);
        g_model = m;
        logf("betterstems: HTDemucs loaded in %.1f s from %s%s", now() - t, compiled.UTF8String,
             RBM_MAC_X86 ? (cfg.computeUnits == MLComputeUnitsCPUOnly ? " on the CPU" : " for the GPU") : "");
        return true;
    }
}

bool predict(const float* mix, int length, const float* mag, int bins, int frames, int sources,
             std::vector<float>& spec, std::vector<float>& wave, std::string* error) {
    @autoreleasepool {
        NSError* err = nil;
        id<MLFeatureProvider> in = [[MLDictionaryFeatureProvider alloc]
            initWithDictionary:@{@"mix": array((void*)mix, @[@1, @2, @(length)]),
                                 @"mag": array((void*)mag, @[@1, @4, @(bins), @(frames)])}
                         error:&err];
        id<MLFeatureProvider> res = in ? [g_model predictionFromFeatures:in error:&err] : nil;
        if (!res || !floats([res featureValueForName:@"spec"].multiArrayValue, (size_t)sources * 4 * bins * frames, spec) ||
            !floats([res featureValueForName:@"wave"].multiArrayValue, (size_t)sources * 2 * length, wave)) {
            *error = err ? err.localizedDescription.UTF8String : "unexpected output";
            return false;
        }
        return true;
    }
}

int level() { return 0; }
bool onGpu() { return true; }
bool safer(int) { return false; }  // (Core ML: the CPU alone is the only other choice, and it is slow)

void unload() { g_model = nil; }

}  // namespace betterstems_backend
