#pragma once
#include <cstddef>
#include <cstdint>
#include "audio_position.h"

namespace utsushimi {
inline constexpr size_t kDirectionWindow = 1024, kDirectionFft = 2048;
inline constexpr size_t kDirectionHop = 2048; // 42.67ms, 50% acquisition duty.
inline constexpr float kMicSpacingM = 0.100f, kSoundSpeedMps = 343.0f;
struct DirectionWindow {
    int32_t pcm[kDirectionWindow * 2]{};
    AudioPosition position;
    uint32_t sequence = 0;
    int64_t end_us = 0; // RX observation time, not an acoustic timestamp.
};
// Same collector in host tests and RX; no floating point or allocation here.
class DirectionCollector {
public:
    void reset() { used_ = 0; skip_ = 0; initialized_ = false; }
    template<class Publish> void add(const int32_t *pcm, size_t frames, int64_t end_us, AudioPosition position, Publish publish) {
        if (!initialized_ || position.epoch != epoch_ || position.first != next_sample_) reset();
        initialized_ = true; epoch_ = position.epoch; next_sample_ = position.first + frames;
        for (size_t i = 0; i < frames; ++i) {
            if (skip_) { --skip_; continue; }
            window_.pcm[2 * used_] = pcm[2 * i];
            window_.pcm[2 * used_ + 1] = pcm[2 * i + 1];
            if (++used_ == kDirectionWindow) {
                window_.end_us = end_us - int64_t((frames - i - 1) * 1000000 / 48000);
                window_.position = {position.epoch, position.first + i + 1 - kDirectionWindow};
                window_.sequence = ++sequence_;
                publish(window_);
                skip_ = kDirectionHop - kDirectionWindow;
                used_ = 0;
            }
        }
    }
private:
    DirectionWindow window_;
    size_t used_ = 0, skip_ = 0;
    uint32_t sequence_ = 0, epoch_ = 0;
    uint64_t next_sample_ = 0;
    bool initialized_ = false;
};
struct DirectionResult {
    bool valid = false;
    const char *reason = "low_energy";
    float angle_deg = 0, lag_samples = 0, tdoa_us = 0;
    float peak = 0, normalized_peak = 0, bandwidth_hz = 0, peak_ratio = 0, left_rms = 0, right_rms = 0;
};
// Callback transforms interleaved complex floats in-place. Inverse includes 1/N.
using DirectionTransform = void (*)(void *, float *, bool inverse);
class SoundDirection {
public:
    SoundDirection();
    DirectionResult estimate(const DirectionWindow &, DirectionTransform, void *context);
private:
    float hann_[kDirectionWindow]{};
    alignas(16) float left_[2 * kDirectionFft]{}, right_[2 * kDirectionFft]{};
};
}
