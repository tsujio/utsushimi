#include "wake_direction.h"
#include <algorithm>
#include <cmath>
#include <limits>
namespace utsushimi {
void WakeDirectionMatcher::set_epoch(uint32_t epoch) {
    if (!initialized_ || epoch_ != epoch) {
        used_ = next_ = 0;
        epoch_ = epoch; initialized_ = true;
    }
}
void WakeDirectionMatcher::add(const DirectionWindow &w, const DirectionResult &r) {
    // Do not resurrect old in-flight work after an RX gap.
    if (!initialized_ || w.position.epoch != epoch_) return;
    history_[next_] = {r, w.position.first, w.position.first + kDirectionWindow, w.sequence};
    next_ = (next_ + 1) % history_.size();
    used_ = std::min(used_ + 1, history_.size());
}
bool WakeDirectionMatcher::begin(const WakeDirectionRequest &r, WakeDirectionSelection &old) {
    const bool superseded = active_;
    if (superseded) {
        old = {};
        old.request = request_;
        old.reason = "superseded";
        old.discard = true;
    }
    request_ = r; active_ = true;
    return superseded;
}
bool WakeDirectionMatcher::poll(int64_t now, WakeDirectionSelection &out) {
    if (!active_) return false;
    const char *failure = nullptr;
    if (!initialized_ || request_.epoch != epoch_) failure = "epoch_mismatch";
    else if (now < request_.detected_us || now - request_.detected_us > kWakeRequestMaxAgeUs) failure = "stale_request";
    else if (request_.sample_end < request_.clean_start) failure = "bad_audio_position";
    else if (now - request_.detected_us < kWakeDirectionWaitUs) return false;
    active_ = false;
    if (failure) {
        out = {};
        out.request = request_;
        out.reason = failure;
        out.discard = true;
    } else {
        out = select();
    }
    return true;
}
WakeDirectionSelection WakeDirectionMatcher::select() const {
    WakeDirectionSelection out;
    out.request = request_;
    out.range_end = request_.sample_end;
    out.range_first = std::max(request_.clean_start, out.range_end > kWakeDirectionLookback ?
                              out.range_end - kWakeDirectionLookback : uint64_t(0));
    // Chronological indices into the ring; no PCM or heap allocations.
    std::array<const Entry *, 96> eligible{};
    unsigned count = 0;
    for (size_t i = 0; i < used_; ++i) {
        const auto &e = history_[(next_ + history_.size() - used_ + i) % history_.size()];
        if (e.first >= out.range_first && e.end <= out.range_end) eligible[count++] = &e;
    }
    out.analyzed = count;
    if (!count) { out.reason = "no_history"; return out; }
    out.missing = eligible[count-1]->sequence - eligible[0]->sequence + 1 - count;
    const auto &oldest = history_[(next_ + history_.size() - used_) % history_.size()];
    if (used_ == history_.size() && oldest.first > out.range_first) {
        out.reason = "history_overwritten"; return out;
    }
    // Newest supported group wins; simultaneous separated groups => unknown.
    for (unsigned stop = count; stop > 0; --stop) {
        const Entry &latest = *eligible[stop-1];
        if (!latest.result.valid) continue;
        bool found = false;
        float chosen = 0;
        for (unsigned anchor = 0; anchor < stop; ++anchor) {
            const auto &base = *eligible[anchor];
            if (!base.result.valid || latest.end - base.end > kWakeDirectionGroupSpan) continue;
            const float lo = base.result.lag_samples;
            std::array<float, 96> lags{};
            unsigned support = 0;
            uint64_t first = latest.first;
            float min_norm = std::numeric_limits<float>::max(), min_ratio = min_norm;
            for (unsigned j = 0; j < stop; ++j) {
                const auto &e = *eligible[j];
                if (!e.result.valid || latest.end - e.end > kWakeDirectionGroupSpan ||
                    e.result.lag_samples < lo || e.result.lag_samples > lo + 2.0f) continue;
                lags[support++] = e.result.lag_samples;
                first = std::min(first, e.first);
                min_norm = std::min(min_norm, e.result.normalized_peak);
                min_ratio = std::min(min_ratio, e.result.peak_ratio);
            }
            if (support < 3) continue;
            std::sort(lags.begin(), lags.begin() + support);
            const float median = (lags[(support-1)/2] + lags[support/2]) * 0.5f;
            if (found && std::abs(median - chosen) > 2.0f) {
                out.valid = false; out.reason = "competing_directions"; return out;
            }
            // Only choose groups containing the newest window. Alternatives
            // in the same 250ms are still checked for ambiguity below.
            if (latest.result.lag_samples < lo || latest.result.lag_samples > lo + 2.0f) continue;
            if (!found || support > out.support) {
                chosen = median; found = true;
                out.support = support; out.support_first = first; out.support_end = latest.end;
                out.min_norm_peak = min_norm; out.min_ratio = min_ratio;
            }
        }
        if (found) {
            // Check disjoint supported directions regardless of anchor order.
            for (unsigned anchor = 0; anchor < stop; ++anchor) {
                const auto &base = *eligible[anchor];
                if (!base.result.valid || latest.end - base.end > kWakeDirectionGroupSpan) continue;
                unsigned other = 0;
                for (unsigned j = 0; j < stop; ++j) {
                    const auto &e = *eligible[j];
                    if (e.result.valid && latest.end - e.end <= kWakeDirectionGroupSpan &&
                        e.result.lag_samples >= base.result.lag_samples &&
                        e.result.lag_samples <= base.result.lag_samples + 2.0f &&
                        std::abs(e.result.lag_samples - chosen) > 2.0f) ++other;
                }
                if (other >= 3) { out.reason = "competing_directions"; return out; }
            }
            constexpr float max_lag = 48000 * kMicSpacingM / kSoundSpeedMps;
            if (std::abs(chosen) > max_lag) { out.reason = "unphysical_lag"; return out; }
            out.lag_samples = chosen;
            out.angle_deg = std::asin(std::clamp(chosen / max_lag, -1.0f, 1.0f)) * 57.295779513f;
            out.valid = true; out.reason = "ok";
            return out;
        }
    }
    return out;
}
}
