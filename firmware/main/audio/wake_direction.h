#pragma once
#include "sound_direction.h"
#include <array>
namespace utsushimi {
inline constexpr uint64_t kWakeDirectionLookback = 38400; // 800ms at 48kHz.
inline constexpr uint64_t kWakeDirectionGroupSpan = 12000; // 250ms.
inline constexpr int64_t kWakeDirectionWaitUs = 200000;
inline constexpr int64_t kWakeRequestMaxAgeUs = 500000;
struct WakeDirectionRequest {
    uint32_t id = 0, epoch = 0;
    uint64_t sample_end = 0, clean_start = 0;
    int64_t detected_us = 0;
};
struct WakeDirectionSelection {
    WakeDirectionRequest request;
    bool valid = false;
    bool discard = false; // Invalid recognition, rather than an unknown direction.
    const char *reason = "insufficient_support";
    float lag_samples = 0, angle_deg = 0, min_norm_peak = 0, min_ratio = 0;
    uint64_t range_first = 0, range_end = 0, support_first = 0, support_end = 0;
    unsigned analyzed = 0, support = 0, missing = 0;
};
// Single direction-task owner. Fixed metadata history; never stores PCM.
class WakeDirectionMatcher {
public:
    void set_epoch(uint32_t epoch);
    void add(const DirectionWindow &, const DirectionResult &);
    // Return an unknown result for an interrupted older request, if any.
    bool begin(const WakeDirectionRequest &, WakeDirectionSelection &superseded);
    bool poll(int64_t now_us, WakeDirectionSelection &);
private:
    struct Entry {
        DirectionResult result;
        uint64_t first = 0, end = 0;
        uint32_t sequence = 0;
    };
    WakeDirectionSelection select() const;
    std::array<Entry, 96> history_{};
    size_t used_ = 0, next_ = 0;
    uint32_t epoch_ = 0;
    bool initialized_ = false, active_ = false;
    WakeDirectionRequest request_;
};
static_assert(sizeof(WakeDirectionMatcher) <= 12 * 1024, "Keep direction history bounded");
}
