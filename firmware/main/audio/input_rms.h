#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace utsushimi {
// INMP441: signed 24-bit sample in bits 31..8. Ignore undriven low bits.
// Caller resets after each 4800-sample window; sums and centering fit int64_t.
class InputRms {
public:
    static int32_t decode(int32_t word) {
        const uint32_t bits = static_cast<uint32_t>(word) >> 8;
        return static_cast<int32_t>(bits & 0x7fffffu) -
               static_cast<int32_t>(bits & 0x800000u);
    }
    void add(int32_t word) {
        // Caller resets every 4800 samples. Signed 24-bit squares and all
        // intermediates below fit int64_t at that window size.
        const int64_t sample = decode(word);
        sum_ += sample;
        squares_ += sample * sample;
        ++count_;
    }
    uint32_t count() const { return count_; }
    double rms() const {
        if (!count_) return 0;
        // Center in integer arithmetic before converting to double: preserve
        // even 1-LSB variations near full-scale DC without cancellation.
        const int64_t center = sum_ / count_;
        const int64_t centered = squares_ - 2 * center * sum_ + count_ * center * center;
        const double residual_mean = double(sum_ % count_) / count_;
        const double variance = double(centered) / count_ - residual_mean * residual_mean;
        return std::sqrt(std::max(0.0, variance)) / 8388608.0;
    }
private:
    uint32_t count_ = 0;
    int64_t sum_ = 0;
    int64_t squares_ = 0;
};

// A frame always advances both channels; resetting discards both partial windows.
class StereoInputRms {
public:
    void add(int32_t left, int32_t right) {
        left_.add(left);
        right_.add(right);
    }
    uint32_t count() const { return left_.count(); }
    double left_rms() const { return left_.rms(); }
    double right_rms() const { return right_.rms(); }
private:
    InputRms left_, right_;
};
}
