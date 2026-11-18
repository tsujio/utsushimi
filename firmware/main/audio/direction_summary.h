#pragma once
#include "sound_direction.h"
#include <algorithm>
#include <cstring>
namespace utsushimi {
// Worker-owned, bounded 500ms report. Retain an actual valid window, never an
// average angle that could combine different sources. Counts include all work.
struct DirectionSummary {
    uint32_t analyzed = 0, valid = 0, skipped = 0, stale = 0;
    uint32_t low_energy = 0, weak = 0, ambiguous = 0, narrow = 0, unphysical = 0;
    int64_t first_us = 0, last_us = 0, result_end_us = 0, compute_max_us = 0;
    DirectionResult representative;
    void add(const DirectionResult &r, int64_t end_us, int64_t compute_us) {
        if (!analyzed) first_us = end_us;
        last_us = end_us;
        const bool choose = !analyzed || (r.valid && !representative.valid) ||
            (r.valid == representative.valid && (r.valid ? r.normalized_peak > representative.normalized_peak :
             std::min(r.left_rms, r.right_rms) > std::min(representative.left_rms, representative.right_rms)));
        if (choose) { representative = r; result_end_us = end_us; }
        ++analyzed; valid += r.valid;
        if (!r.valid) {
            if (!std::strcmp(r.reason, "low_energy")) ++low_energy;
            else if (!std::strcmp(r.reason, "weak_peak")) ++weak;
            else if (!std::strcmp(r.reason, "ambiguous_peak")) ++ambiguous;
            else if (!std::strcmp(r.reason, "narrow_band")) ++narrow;
            else if (!std::strcmp(r.reason, "unphysical_lag")) ++unphysical;
        }
        compute_max_us = std::max(compute_max_us, compute_us);
    }
};
}
