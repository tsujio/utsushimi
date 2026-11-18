#pragma once
#include "sdkconfig.h"
#include <cstddef>
#include <cstdint>
#include "audio_position.h"
#include "wake_direction.h"
namespace utsushimi {
#if CONFIG_UTSUSHIMI_SOUND_DIRECTION
void start_sound_direction();
void submit_direction_audio(const int32_t *, size_t frames, int64_t end_us, AudioPosition position);
void direction_audio_gap(AudioPosition position);
void submit_wake_direction(const WakeDirectionRequest &);
#else
inline void start_sound_direction() {}
inline void submit_direction_audio(const int32_t *, size_t, int64_t, AudioPosition) {}
inline void direction_audio_gap(AudioPosition) {}
inline void submit_wake_direction(const WakeDirectionRequest &) {}
#endif
}
