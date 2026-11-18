#pragma once
#include <cstddef>
#include <cstdint>
namespace utsushimi {
// RX alone advances this clock. Positions count stereo frames, not slot words.
struct AudioPosition { uint32_t epoch = 0; uint64_t first = 0; };
class AudioSampleClock {
public:
    AudioPosition take(size_t frames) { auto p = next_; next_.first += frames; return p; }
    AudioPosition gap() { ++next_.epoch; next_.first = 0; return next_; }
private:
    AudioPosition next_;
};
}
