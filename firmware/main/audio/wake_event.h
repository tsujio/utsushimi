#pragma once
#include "wake_direction.h"
#include <cmath>

namespace utsushimi {
struct WakeWordEvent {
    WakeDirectionRequest request;
    int64_t audio_end_us = 0; // RX observation time, monotonic boot clock.
    const char *reason = nullptr;
    bool direction_valid = false;
    float angle_deg = 0;
};

// Body-loop owner. Both mailboxes retain their latest value; consume each
// recognition once, including discards, without waiting on either producer.
class WakeEventResolver {
public:
    bool resolve(WakeWordEvent wake, const WakeDirectionSelection &selection,
                 uint32_t epoch, int64_t now, WakeWordEvent &out) {
        const auto &request = wake.request;
        if (request.detected_us <= last_detected_us_ || now < request.detected_us) return false;
        const auto age = now - request.detected_us;
        if (request.epoch != epoch || request.sample_end < request.clean_start || age > kWakeRequestMaxAgeUs) {
            last_detected_us_ = request.detected_us;
            return false;
        }
        if (selection.request.id == request.id && selection.request.epoch == request.epoch &&
            selection.request.sample_end == request.sample_end &&
            selection.request.detected_us == request.detected_us) {
            if (selection.discard) {
                last_detected_us_ = request.detected_us;
                return false;
            }
            wake.direction_valid = selection.valid && std::isfinite(selection.angle_deg);
            wake.angle_deg = wake.direction_valid ? selection.angle_deg : 0;
            wake.reason = selection.valid && !wake.direction_valid ? "nonfinite_angle" : selection.reason;
        }
        // Allow scheduling headroom beyond the matcher's 200ms selection wait.
        if (!wake.reason && age < kWakeDirectionWaitUs + 200000) return false;
        if (!wake.reason) wake.reason = "direction_timeout";
        last_detected_us_ = request.detected_us;
        out = wake;
        return true;
    }
private:
    int64_t last_detected_us_ = -1;
};
}
