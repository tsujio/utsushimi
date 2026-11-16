#include "audio/input_rms.h"
#include <cassert>
#include <cmath>
#include <cstdint>
using utsushimi::InputRms;
static int32_t pack(int32_t sample) {
    const uint32_t bits = (static_cast<uint32_t>(sample) << 8) | 0xabu;
    // Avoid implementation-defined conversion of out-of-range unsigned values.
    return bits <= INT32_MAX ? int32_t(bits) : -1 - int32_t(~bits);
}
int main() {
    assert(InputRms::decode(pack(-8388608)) == -8388608);
    assert(InputRms::decode(pack(8388607)) == 8388607);
    assert(InputRms::decode(pack(-1)) == -1);
    InputRms dc;
    assert(dc.rms() == 0);
    for (int i = 0; i < 4800; ++i) dc.add(pack(1234567));
    assert(dc.count() == 4800 && dc.rms() == 0);
    InputRms wave;
    for (int i = 0; i < 4800; ++i) {
        const int32_t sample = 2000000 + int32_t(1000000 * std::sin(i * 2 * 3.141592653589793 / 48));
        wave.add(pack(sample));
    }
    assert(std::abs(wave.rms() - 1000000 / 8388608.0 / std::sqrt(2.0)) < 1e-7);
    InputRms limits;
    for (int i = 0; i < 4800; ++i) limits.add(pack(i % 2 ? 8388607 : -8388608));
    assert(std::isfinite(limits.rms()) && limits.rms() > 0.999999);

    // Exercise the largest centering intermediates and exact DC cancellation.
    for (int32_t value : {-8388608, 8388607}) {
        InputRms full_dc;
        for (int i = 0; i < 4800; ++i) full_dc.add(pack(value));
        assert(full_dc.rms() == 0);
    }
    // Compare a partial, nonperiodic window to an independent two-pass result.
    InputRms partial;
    int32_t samples[137];
    long double mean = 0, variance = 0;
    for (int i = 0; i < 137; ++i) {
        samples[i] = (i * 123457 % 16777216) - 8388608;
        partial.add(pack(samples[i]));
        mean += samples[i];
    }
    mean /= 137;
    for (int32_t value : samples) variance += (value - mean) * (value - mean);
    assert(partial.count() == 137);
    assert(std::abs(partial.rms() - double(std::sqrt(variance / 137) / 8388608)) < 1e-12);

    // Tiny AC on nearly full-scale positive/negative DC must survive centering.
    for (int32_t offset : {8388606, -8388607}) {
        InputRms tiny;
        for (int i = 0; i < 4800; ++i) tiny.add(pack(offset + i % 2));
        assert(std::abs(tiny.rms() - 0.5 / 8388608.0) < 1e-20);
    }
    // Nonintegral mean, including a negative remainder and full-scale extrema.
    for (int sign : {-1, 1}) {
        InputRms uneven;
        for (int i = 0; i < 4800; ++i) uneven.add(pack(sign * (i % 3 == 0 ? 8388607 : -8388607)));
        assert(std::abs(uneven.rms() - (8388607 / 8388608.0) * std::sqrt(8.0 / 9.0)) < 1e-12);
    }

    // Different amplitudes and DC offsets must remain independent in each slot.
    utsushimi::StereoInputRms stereo;
    for (int i = 0; i < 4800; ++i) {
        stereo.add(pack(2000000 + (i % 2 ? 1000000 : -1000000)),
                   pack(-3000000 + (i % 2 ? 250000 : -250000)));
    }
    assert(stereo.count() == 4800);
    assert(std::abs(stereo.left_rms() - 1000000 / 8388608.0) < 1e-12);
    assert(std::abs(stereo.right_rms() - 250000 / 8388608.0) < 1e-12);
    // Simulate a discarded partial window, then right-only sound with left DC.
    stereo = {};
    for (int i = 0; i < 137; ++i) stereo.add(pack(i * 1000), pack(-i * 2000));
    stereo = {};
    assert(stereo.count() == 0 && stereo.left_rms() == 0 && stereo.right_rms() == 0);
    for (int i = 0; i < 4800; ++i)
        stereo.add(pack(1234567), pack(i % 2 ? 500000 : -500000));
    assert(stereo.count() == 4800 && stereo.left_rms() == 0);
    assert(std::abs(stereo.right_rms() - 500000 / 8388608.0) < 1e-12);
    stereo = {};
    for (int i = 0; i < 4800; ++i)
        stereo.add(pack(i % 2 ? 500000 : -500000), pack(-1234567));
    assert(stereo.right_rms() == 0);
    assert(std::abs(stereo.left_rms() - 500000 / 8388608.0) < 1e-12);
}
