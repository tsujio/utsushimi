#pragma once
#include "sdkconfig.h"
#include <cstddef>
#include <cstdint>
#include "audio_position.h"
#include "wake_direction.h"
namespace utsushimi {
uint32_t direction_stream_epoch();
void direction_audio_gap(AudioPosition position);
#if CONFIG_UTSUSHIMI_SOUND_DIRECTION
void start_sound_direction();
void submit_direction_audio(const int32_t *, size_t frames, int64_t end_us, AudioPosition position);
const char *submit_wake_direction(const WakeDirectionRequest &);
void peek_wake_direction(WakeDirectionSelection &);
#else
inline void start_sound_direction() {}
inline void submit_direction_audio(const int32_t *, size_t, int64_t, AudioPosition) {}
inline const char *submit_wake_direction(const WakeDirectionRequest &) { return "disabled"; }
inline void peek_wake_direction(WakeDirectionSelection &) {}
#endif
}
