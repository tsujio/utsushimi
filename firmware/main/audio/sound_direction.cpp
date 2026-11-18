#include "sound_direction.h"
#include "input_rms.h"
#include <algorithm>
#include <cmath>
#include <iterator>

namespace utsushimi {
SoundDirection::SoundDirection() {
    for (size_t i = 0; i < kDirectionWindow; ++i)
        hann_[i] = 0.5f - 0.5f * std::cos(6.28318530718f * i / (kDirectionWindow - 1));
}
DirectionResult SoundDirection::estimate(const DirectionWindow &window, DirectionTransform fft, void *context) {
    DirectionResult out;
    StereoInputRms rms;
    float mean_l = 0, mean_r = 0;
    for (size_t i = 0; i < kDirectionWindow; ++i) {
        rms.add(window.pcm[2*i], window.pcm[2*i+1]);
        mean_l += InputRms::decode(window.pcm[2*i]) * hann_[i];
        mean_r += InputRms::decode(window.pcm[2*i+1]) * hann_[i];
    }
    out.left_rms = rms.left_rms(); out.right_rms = rms.right_rms();
    // Provisional -60dBFS on BOTH channels; not a speech/VAD classifier.
    if (std::min(out.left_rms, out.right_rms) < 0.001f) return out;
    // Weighted mean avoids injecting a shared DC-shaped Hann pulse when a
    // transient falls at a strongly attenuated window edge.
    mean_l /= (kDirectionWindow - 1) * 0.5f; mean_r /= (kDirectionWindow - 1) * 0.5f;
    std::fill(std::begin(left_), std::end(left_), 0);
    std::fill(std::begin(right_), std::end(right_), 0);
    for (size_t i = 0; i < kDirectionWindow; ++i) {
        const float hann = hann_[i];
        left_[2*i] = (InputRms::decode(window.pcm[2*i]) - mean_l) / 8388608.0f * hann;
        right_[2*i] = (InputRms::decode(window.pcm[2*i+1]) - mean_r) / 8388608.0f * hann;
    }
    fft(context, left_, false); fft(context, right_, false);
    float max_magnitude = 0;
    for (size_t k = 0; k < kDirectionFft; ++k) {
        const float re = left_[2*k]*right_[2*k] + left_[2*k+1]*right_[2*k+1];
        const float im = left_[2*k+1]*right_[2*k] - left_[2*k]*right_[2*k+1];
        const float mag = std::sqrt(re*re + im*im);
        left_[2*k] = re; left_[2*k+1] = im;
        right_[2*k] = mag;
        max_magnitude = std::max(max_magnitude, mag);
    }
    // Relative regularisation avoids amplifying near-empty spectral bins.
    const float epsilon = std::max(1e-12f, max_magnitude * 0.001f);
    float weight_sum = 0;
    for (size_t k = 0; k < kDirectionFft; ++k) {
        weight_sum += right_[2*k] / (right_[2*k] + epsilon);
        left_[2*k] /= right_[2*k] + epsilon;
        left_[2*k+1] /= right_[2*k] + epsilon;
    }
    fft(context, left_, true);
    auto corr = [&](int lag) { return left_[2 * ((lag + int(kDirectionFft)) % int(kDirectionFft))]; };
    constexpr float max_lag = 48000 * kMicSpacingM / kSoundSpeedMps;
    const int bound = int(std::ceil(max_lag)); // 14; include a neighbour for interpolation.
    int best = -bound;
    for (int lag = -bound; lag <= bound; ++lag) if (corr(lag) > corr(best)) best = lag;
    out.peak = corr(best);
    const float band_fraction = weight_sum / kDirectionFft;
    out.bandwidth_hz = band_fraction * 24000;
    // A perfectly aligned band-limited signal peaks at sum(PHAT weights)/N.
    // Normalize by that ceiling rather than assuming every FFT bin is active.
    out.normalized_peak = out.peak / std::max(band_fraction, 1e-6f);
    if (band_fraction < 0.04f) { out.reason = "narrow_band"; return out; }
    // Exclude the bandwidth-dependent main lobe, not a fixed +/-2 samples.
    const int main_lobe = std::clamp(int(std::ceil(0.5f / band_fraction)), 2, 13);
    float competitor = 0, outside_peak = 0;
    // Scan the whole linear-lag domain: a stronger impossible peak must not
    // become a plausible direction merely because the search was constrained.
    for (int lag = -int(kDirectionWindow)+1; lag < int(kDirectionWindow); ++lag) {
        if (std::abs(lag-best) > main_lobe) competitor = std::max(competitor, corr(lag));
        if (std::abs(lag) > bound) outside_peak = std::max(outside_peak, corr(lag));
    }
    out.peak_ratio = out.peak / std::max(competitor, 1e-6f);
    float offset = 0;
    const float a = corr(best-1), b = corr(best), c = corr(best+1);
    const float curvature = a - 2*b + c;
    if (curvature < -1e-6f) offset = std::clamp(0.5f*(a-c)/curvature, -0.5f, 0.5f);
    out.lag_samples = best + offset; // t_left - t_right: left first -> negative.
    out.tdoa_us = out.lag_samples * 1000000 / 48000;
    if (std::abs(out.lag_samples) > max_lag || outside_peak > out.peak * 1.05f) { out.reason = "unphysical_lag"; return out; }
    if (out.normalized_peak < 0.35f) { out.reason = "weak_peak"; return out; }
    if (out.peak_ratio < 1.5f) { out.reason = "ambiguous_peak"; return out; }
    out.angle_deg = std::asin(std::clamp(out.lag_samples / max_lag, -1.0f, 1.0f)) * 57.295779513f;
    out.valid = true; out.reason = "ok";
    return out;
}
}
