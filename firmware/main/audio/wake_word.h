#pragma once
#include <cstddef>
#include <cstdint>
#include "esp_err.h"
#include "audio_position.h"
#include "wake_event.h"
namespace utsushimi {
// Start once, before I2S reader. No hardware ownership. Disabled builds are no-ops.
esp_err_t start_wake_word();
void submit_wake_audio(const int32_t *stereo, size_t frames, int64_t end_us, AudioPosition position);
void wake_audio_gap();
bool take_wake_word_event(WakeWordEvent &event);
}
