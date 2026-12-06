#include "direction_task.h"
#include <atomic>
namespace utsushimi {
namespace { std::atomic<uint32_t> stream_epoch{0}; }
uint32_t direction_stream_epoch() { return stream_epoch.load(); }
}
#if CONFIG_UTSUSHIMI_SOUND_DIRECTION
#include "sound_direction.h"
#include "direction_summary.h"
#include "dl_fft.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <new>
namespace utsushimi {
namespace {
QueueHandle_t pending, wake_requests, wake_selections;
WakeDirectionMatcher *matcher;
DirectionCollector collector; // RX owns collector; one-element mailbox is latest-wins.
dl_fft_f32_t *transform;
SoundDirection *estimator;
void fft(void *, float *data, bool inverse) {
    if (inverse) dl_ifft_f32_run(transform, data);
    else dl_fft_f32_run(transform, data);
}
void log_selection(const WakeDirectionSelection &s) {
    ESP_LOGI("wake_direction", "request=%lu valid=%d reason=%s angle_deg=%.1f lag_samples=%.3f epoch=%lu target_end=%llu range_first=%llu support_first=%llu support_end=%llu support=%u analyzed=%u missing=%u min_norm=%.3f min_ratio=%.2f detected_us=%lld",
        (unsigned long)s.request.id, s.valid, s.reason, double(s.angle_deg), double(s.lag_samples),
        (unsigned long)s.request.epoch, (unsigned long long)s.request.sample_end,
        (unsigned long long)s.range_first, (unsigned long long)s.support_first, (unsigned long long)s.support_end,
        s.support, s.analyzed, s.missing, double(s.min_norm_peak), double(s.min_ratio), (long long)s.request.detected_us);
}
void task(void *) {
    static DirectionWindow window;
    int64_t last_log = esp_timer_get_time();
    uint32_t last_sequence = 0;
    DirectionSummary summary;
    for (;;) {
        const bool received = xQueueReceive(pending, &window, pdMS_TO_TICKS(20)) == pdTRUE;
        matcher->set_epoch(stream_epoch.load());
        if (received) {
            summary.skipped += window.sequence - last_sequence - 1;
            last_sequence = window.sequence;
        }
        const auto now = esp_timer_get_time();
        if (received) {
            if (window.position.epoch != stream_epoch.load() || now < window.end_us || now - window.end_us > 100000) ++summary.stale;
            else {
                const auto result = estimator->estimate(window, fft, nullptr);
                summary.add(result, window.end_us, esp_timer_get_time() - now);
                matcher->set_epoch(stream_epoch.load());
                matcher->add(window, result);
            }
        }
        WakeDirectionRequest request;
        WakeDirectionSelection selection;
        if (xQueueReceive(wake_requests, &request, 0) == pdTRUE && matcher->begin(request, selection)) {
            xQueueOverwrite(wake_selections, &selection);
            log_selection(selection);
        }
        matcher->set_epoch(stream_epoch.load());
        if (matcher->poll(esp_timer_get_time(), selection)) {
            xQueueOverwrite(wake_selections, &selection);
            log_selection(selection);
        }
        if (now - last_log >= 500000 && (summary.analyzed || summary.stale || summary.skipped)) {
#if CONFIG_UTSUSHIMI_DIRECTION_WINDOW_LOGS
            const auto &r = summary.representative;
            ESP_LOGI("sound_direction", "valid=%d reason=%s angle_deg=%.1f lag_samples=%.3f tdoa_us=%.1f peak=%.3f norm_peak=%.3f band_hz=%.0f ratio=%.2f left_rms=%.5f right_rms=%.5f end_us=%lld first_us=%lld last_us=%lld analyzed=%lu valid_windows=%lu low=%lu weak=%lu ambiguous=%lu narrow=%lu unphysical=%lu skipped=%lu stale=%lu compute_max_us=%lld stack_free=%u",
                r.valid, summary.analyzed ? r.reason : "no_fresh_window", double(r.angle_deg), double(r.lag_samples),
                double(r.tdoa_us), double(r.peak), double(r.normalized_peak), double(r.bandwidth_hz), double(r.peak_ratio), double(r.left_rms), double(r.right_rms),
                (long long)summary.result_end_us, (long long)summary.first_us, (long long)summary.last_us,
                (unsigned long)summary.analyzed, (unsigned long)summary.valid, (unsigned long)summary.low_energy,
                (unsigned long)summary.weak, (unsigned long)summary.ambiguous, (unsigned long)summary.narrow,
                (unsigned long)summary.unphysical, (unsigned long)summary.skipped, (unsigned long)summary.stale,
                (long long)summary.compute_max_us, unsigned(uxTaskGetStackHighWaterMark(nullptr)));
#endif
            summary = {};
            last_log = now;
        }
        // Yield even if mailbox stays full; never busy-loop behind RX/WakeNet.
        vTaskDelay(1);
    }
}
}
void start_sound_direction() {
    if (pending) return;
    // Startup only: keep large aligned scratch in PSRAM, FFT tables and
    // task stack in internal RAM. No allocation while receiving audio.
    const auto psram_before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    const auto largest_before = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    const auto internal_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    transform = dl_fft_f32_init(kDirectionFft, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    void *storage = transform ? heap_caps_aligned_alloc(16, sizeof(SoundDirection),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : nullptr;
    if (storage) estimator = new (storage) SoundDirection;
    void *history = estimator ? heap_caps_malloc(sizeof(WakeDirectionMatcher), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : nullptr;
    if (history) matcher = new (history) WakeDirectionMatcher;
    if (matcher) {
        pending = xQueueCreate(1, sizeof(DirectionWindow));
        wake_requests = xQueueCreate(1, sizeof(WakeDirectionRequest));
        wake_selections = xQueueCreate(1, sizeof(WakeDirectionSelection));
    }
    if (pending && wake_requests && wake_selections && xTaskCreatePinnedToCore(task, "sound_direction", 6144, nullptr, tskIDLE_PRIORITY, nullptr, 0) == pdPASS) {
        ESP_LOGI("sound_direction", "Ready window=1024 fft=2048 hop=2048 interval_us=42667 core=0 priority=0 internal_heap_delta=%u psram_heap_delta=%u largest_internal_before=%u history_bytes=%u wake_wait_ms=200 lookback_ms=800",
                 unsigned(internal_before - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                 unsigned(psram_before - heap_caps_get_free_size(MALLOC_CAP_SPIRAM)), unsigned(largest_before), unsigned(sizeof(WakeDirectionMatcher)));
        return;
    }
    ESP_LOGE("sound_direction", "Startup failed: fft=%d scratch=%d queue=%d history=%d requests=%d largest_internal_before=%u internal_free=%u psram_free=%u; direction disabled",
        transform != nullptr, estimator != nullptr, pending != nullptr, matcher != nullptr, wake_requests != nullptr, unsigned(largest_before),
        unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)), unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
    if (pending) vQueueDelete(pending);
    pending = nullptr;
    if (wake_requests) vQueueDelete(wake_requests);
    wake_requests = nullptr;
    if (wake_selections) vQueueDelete(wake_selections);
    wake_selections = nullptr;
    if (matcher) { matcher->~WakeDirectionMatcher(); heap_caps_free(matcher); matcher = nullptr; }
    if (estimator) { estimator->~SoundDirection(); heap_caps_free(estimator); estimator = nullptr; }
    if (transform) { dl_fft_f32_deinit(transform); transform = nullptr; }
}
void submit_direction_audio(const int32_t *pcm, size_t frames, int64_t end_us, AudioPosition position) {
    stream_epoch.store(position.epoch);
    if (pending) collector.add(pcm, frames, end_us, position, [](const DirectionWindow &w) { xQueueOverwrite(pending, &w); });
}
void direction_audio_gap(AudioPosition position) {
    stream_epoch.store(position.epoch);
    collector.reset();
    if (pending) xQueueReset(pending);
}
const char *submit_wake_direction(const WakeDirectionRequest &request) {
    if (wake_requests && xQueueSend(wake_requests, &request, 0) == pdTRUE) return nullptr;
    WakeDirectionSelection result;
    result.request = request;
    result.reason = wake_requests ? "request_queue_full" : "unavailable";
    log_selection(result);
    return result.reason;
}
void peek_wake_direction(WakeDirectionSelection &selection) {
    if (wake_selections) xQueuePeek(wake_selections, &selection, 0);
}
}
#else
namespace utsushimi {
void direction_audio_gap(AudioPosition position) { stream_epoch.store(position.epoch); }
}
#endif
