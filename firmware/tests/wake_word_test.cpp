#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include "audio/wake_event.h"
#include "behavior/body_behavior.h"
#include "audio/pcm_decimator.h"
#include "audio/wake_result.h"
using namespace utsushimi;
uint32_t fixed(void *value) { return *static_cast<uint32_t *>(value); }
void advance(BodyBehavior &body, unsigned us) {
    while (us) { const auto step = std::min(us, 10000u); body.advance(step); us -= step; }
}
double response(double hz) {
    PcmDecimator converter;
    double energy = 0; unsigned count = 0, produced = 0;
    for (unsigned i = 0; i < 48000; ++i) {
        int16_t out;
        const int16_t in = std::lround(12000 * std::sin(2 * 3.141592653589793 * hz * i / 48000));
        if (converter.add(in, out)) {
            ++produced;
            if (i > 2400) { energy += double(out)*out; ++count; }
        }
    }
    assert(produced == 15958); // FIR warmup removes 42 output samples.
    return std::sqrt(energy/count)/(12000/std::sqrt(2.0));
}
void test_direction_gaze(uint32_t &random) {
    using Phase = DirectionGazePhase;
    const float angles[] = {0, -10, 10, -35, 35, -60, 60, -90, 90};
    const float targets[] = {0, 0, 0, -0.4f, 0.4f, -0.8f, 0.8f, -0.8f, 0.8f};
    for (unsigned i = 0; i < sizeof(angles) / sizeof(*angles); ++i) {
        BodyBehavior body({fixed, &random});
        assert(body.wake_gaze(true, angles[i]));
        assert(body.direction_phase() == Phase::move && body.gaze_x() == 0 && !body.searching());
        body.advance(39000);
        body.advance(61000);
        assert(std::abs(body.gaze_x() - targets[i] / 2) < 1e-6f);
        body.advance(99999);
        const float before_hold = body.gaze_x();
        body.advance(1);
        assert(body.direction_phase() == Phase::hold && std::abs(body.gaze_x() - targets[i]) < 1e-6f);
        assert(std::abs(body.gaze_x() - before_hold) < 1e-6f);
        body.advance(2499999);
        assert(body.direction_phase() == Phase::hold);
        assert(!body.wake_gaze(true, -angles[i]));
        body.advance(1);
        assert(body.direction_phase() == Phase::returning && std::abs(body.gaze_x() - targets[i]) < 1e-6f);
        body.advance(150000);
        assert(std::abs(body.gaze_x() - targets[i] / 2) < 1e-6f);
        body.advance(149999);
        assert(body.direction_phase() == Phase::returning && std::abs(body.gaze_x()) < 1e-6f);
        body.advance(1);
        assert(body.direction_phase() == Phase::idle && body.gaze_x() == 0);
    }

    for (float invalid : {std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        BodyBehavior body({fixed, &random});
        assert(body.wake_gaze(true, invalid) && body.searching());
        body.advance(300000);
        assert(std::abs(body.gaze_x()) == 0.8f);
    }

    BodyBehavior body({fixed, &random});
    while (!body.action_count()) body.advance(10000);
    assert(body.wake_gaze(true, -60));
    body.input(BodyEvent::petting_detected);
    advance(body, 50000);
    assert(body.blink_openness() < 1 && body.expression_openness() < 1);
    const float before_touch = body.gaze_x();
    body.input(BodyEvent::touch_started);
    assert(body.direction_phase() == Phase::returning && body.gaze_x() == before_touch);
    advance(body, 150000);
    assert(body.touch_gaze_offset() == -0.3f && body.gaze_x() == before_touch / 2);
    advance(body, 4000000);
    assert(!body.wake_gaze(true, 60) && !body.wake_gaze(false, 0));
    body.input(BodyEvent::touch_ended);
    advance(body, 350000);
    assert(body.direction_phase() == Phase::idle && !body.searching() && body.gaze_x() == 0);

    BodyBehavior cooldown({fixed, &random});
    assert(cooldown.wake_gaze(true, 60));
    cooldown.advance(300000);
    cooldown.input(BodyEvent::touch_started);
    cooldown.input(BodyEvent::touch_ended);
    cooldown.advance(2699999);
    assert(cooldown.direction_phase() == Phase::idle && !cooldown.wake_gaze(true, -60));
    cooldown.advance(1);
    assert(cooldown.wake_gaze(true, -60));

    BodyBehavior fast({fixed, &random}, {}, {1000000, 0.8f});
    assert(fast.wake_gaze(true, 60));
    fast.advance(2999999);
    assert(!fast.wake_gaze(false, 0)); // Active even after configured cooldown.
    fast.advance(1);
    assert(fast.wake_gaze(false, 0));
}

void test_wake_events(uint32_t &random) {
    WakeEventResolver resolver;
    WakeWordEvent event;
    WakeWordEvent pending{{1, 0, 48000, 0, 1000000}, 990000};
    WakeDirectionSelection selection;
    BodyBehavior body({fixed, &random});
    assert(!resolver.resolve(pending, selection, 0, 1199999, event));
    assert(!body.searching() && body.direction_phase() == DirectionGazePhase::idle);
    selection.request = pending.request;
    selection.valid = true;
    selection.angle_deg = -35;
    assert(resolver.resolve(pending, selection, 0, 1290000, event));
    assert(event.direction_valid && body.wake_gaze(event.direction_valid, event.angle_deg));
    assert(body.direction_phase() == DirectionGazePhase::move && body.direction_target_x() == -0.4f);
    assert(!resolver.resolve(pending, selection, 0, 1300000, event));

    body.advance(3000000);
    const auto older = pending;
    pending.request = {2, 0, 96000, 0, 4000000};
    assert(!resolver.resolve(pending, selection, 0, 4200000, event)); // Previous ID.
    selection.request = pending.request;
    ++selection.request.sample_end;
    assert(!resolver.resolve(pending, selection, 0, 4210000, event)); // Wrong audio position.
    selection.request = pending.request;
    selection.valid = false;
    assert(resolver.resolve(pending, selection, 0, 4220000, event));
    assert(!event.direction_valid && body.wake_gaze(event.direction_valid, event.angle_deg) && body.searching());

    pending.request = {3, 0, 144000, 0, 7000000};
    assert(!resolver.resolve(pending, selection, 0, 7399999, event));
    assert(resolver.resolve(pending, selection, 0, 7400000, event));
    assert(!event.direction_valid && !std::strcmp(event.reason, "direction_timeout"));
    selection.request = pending.request;
    selection.valid = true;
    assert(!resolver.resolve(pending, selection, 0, 7410000, event)); // Late result after fallback.

    pending.request = {4, 0, 192000, 0, 10000000};
    selection.request = pending.request;
    selection.discard = true;
    selection.reason = "superseded";
    assert(!resolver.resolve(pending, selection, 0, 10200000, event));
    assert(!resolver.resolve(pending, {}, 0, 10400000, event));
    pending.request = {5, 1, 48000, 0, 13000000};
    assert(!resolver.resolve(pending, selection, 1, 13200000, event));
    selection.request = pending.request;
    selection.discard = false;
    selection.angle_deg = std::numeric_limits<float>::quiet_NaN();
    assert(resolver.resolve(pending, selection, 1, 13200000, event));
    assert(!event.direction_valid && !std::strcmp(event.reason, "nonfinite_angle"));
    assert(!resolver.resolve(older, {}, 0, 1400000, event));

    pending.request = {6, 1, 96000, 0, 16000000};
    assert(!resolver.resolve(pending, {}, 2, 16400000, event));
    pending.request = {7, 2, 48000, 0, 19000000};
    assert(!resolver.resolve(pending, {}, 2, 19500001, event));
    pending.request = {8, 2, 96000, 0, 22000000};
    pending.reason = "request_queue_full";
    assert(resolver.resolve(pending, {}, 2, 22000000, event));
    assert(!event.direction_valid && !std::strcmp(event.reason, "request_queue_full"));
}
int main() {
    static_assert(classify_wake_result(-1) == WakeResult::verified);
    static_assert(classify_wake_result(0) == WakeResult::none);
    static_assert(classify_wake_result(1) == WakeResult::detected);
    static_assert(classify_wake_result(2) == WakeResult::detected);
    static_assert(classify_wake_result(-2) == WakeResult::error);
    for (uint32_t direction : {0u, 1u}) {
        BodyBehavior body({fixed, &direction});
        BodyBehavior baseline({fixed, &direction});
        body.input(BodyEvent::wake_word_detected);
        assert(body.searching() && body.search_count() == 1 && body.search_gaze_x() == 0);
        const float side = direction ? 0.8f : -0.8f;
        advance(body, 150000); assert(std::abs(body.search_gaze_x() - side/2) < 1e-6);
        advance(body, 150000); assert(body.search_gaze_x() == side);
        advance(body, 200000); assert(std::abs(body.search_gaze_x()) < 1e-6);
        advance(body, 200000); assert(body.search_gaze_x() == -side);
        advance(body, 150000); assert(std::abs(body.search_gaze_x() + side/2) < 1e-6);
        advance(body, 150000); assert(!body.searching() && body.search_gaze_x() == 0);
        body.input(BodyEvent::wake_word_detected); assert(body.search_count() == 1);
        advance(body, 2000000);
        // Keep model time equal and compare blinking during a subsequent search.
        advance(baseline, 3000000);
        body.input(BodyEvent::wake_word_detected);
        bool blink = false;
        for (unsigned i = 0; i < 100; ++i) {
            body.advance(10000); baseline.advance(10000);
            assert(body.blink_openness() == baseline.blink_openness());
            blink |= body.blink_openness() < 1;
            for (int j=0;j<10;++j) body.input(BodyEvent::wake_word_detected);
            assert(body.search_count() == 2 && std::abs(body.search_gaze_x()) <= 0.8f);
        }
        // A guaranteed blink overlap is covered below using a known active blink.
        (void)blink;
        advance(body, 2000000);
        body.input(BodyEvent::wake_word_detected); advance(body, 150000);
        const auto x = body.search_gaze_x();
        body.input(BodyEvent::touch_started);
        assert(body.search_gaze_x() == x);
        advance(body, 150000); assert(body.touch_gaze_offset() == -0.3f);
        advance(body, 150000); assert(!body.searching() && body.search_gaze_x() == 0);
        advance(body, 4000000);
        body.input(BodyEvent::wake_word_detected); assert(!body.searching()); // holding wins even after reflex
        body.input(BodyEvent::touch_ended);
        body.input(BodyEvent::petting_detected);
        const float valence = body.state().valence;
        body.input(BodyEvent::wake_word_detected); assert(body.searching() && body.state().valence == valence);
        body.advance(10000000); assert(!body.searching() && body.search_gaze_x() == 0);
    }
    uint32_t random = 0;
    test_direction_gaze(random);
    test_wake_events(random);
    BodyBehavior touch_priority({fixed, &random});
    touch_priority.input(BodyEvent::touch_started);
    advance(touch_priority, 50000);
    touch_priority.input(BodyEvent::touch_ended);
    touch_priority.input(BodyEvent::wake_word_detected);
    assert(!touch_priority.searching()); // touch return still has priority
    advance(touch_priority, 350000);
    touch_priority.input(BodyEvent::wake_word_detected);
    assert(touch_priority.searching());
    BodyBehavior short_cooldown({fixed, &random}, {}, {1000000, 9.0f});
    short_cooldown.input(BodyEvent::wake_word_detected);
    advance(short_cooldown, 300000);
    assert(std::abs(short_cooldown.search_gaze_x()) == 1); // clamp geometry
    advance(short_cooldown, 700000);
    short_cooldown.input(BodyEvent::wake_word_detected);
    assert(short_cooldown.search_count() == 2); // adjustable 1s cooldown

    BodyBehavior blinking({fixed, &random});
    while (!blinking.action_count()) blinking.advance(10000);
    blinking.input(BodyEvent::wake_word_detected);
    advance(blinking, 50000);
    assert(blinking.searching() && blinking.blink_openness() < 1);
    AudioContinuity continuity;
    assert(!continuity.accept(0,0,1000,1000));
    assert(continuity.accept(1,0,6000,7000));
    assert(!continuity.accept(3,0,16000,17000)); // bounded queue lost block
    assert(continuity.accept(4,0,21000,22000));
    assert(!continuity.accept(5,1,26000,27000)); // DMA overflow/error
    assert(!continuity.accept(6,1,31000,400000)); // stale
    assert(continuity.accept(7,1,405000,406000));
    assert(!continuity.accept(8,1,500000,406000)); // bad timestamp
    int16_t frame[512]{};
    WakePcmInput stream(frame, 512);
    assert(!stream.begin(0, 0, 0, 0));
    assert(stream.begin(1, 0, 5000, 5000));
    for (int i=0;i<1000;++i) assert(!stream.add(20000)); // incomplete frame
    assert(!stream.begin(3, 0, 15000, 15000)); // lost block must discard partial frame + FIR
    assert(stream.begin(4, 0, 20000, 20000));
    int completed=0;
    for (int i=0;i<2000;++i) if(stream.add(-10000)) {
        ++completed;
        for(auto sample : frame) assert(std::abs(sample+10000)<=1);
    }
    assert(completed==1);
    assert(!stream.begin(5,1,25000,25000)); // DMA loss resets again
    for(int i=0;i<126;++i) assert(!stream.add(32767));
    PcmDecimator converter;
    int16_t out=0; unsigned outputs=0;
    for(int i=0;i<4800;++i) if(converter.add(10000,out)) {++outputs; assert(std::abs(out-10000)<=1);}
    assert(outputs==1558);
    for (int level : {-32768, 32767}) {
        PcmDecimator full_scale;
        for(int i=0;i<1000;++i) if(full_scale.add(static_cast<int16_t>(level),out))
            assert(std::abs(int(out)-level)<=1);
    }
    converter.reset();
    for(int i=0;i<126;++i) assert(!converter.add(-20000,out));
    for(int i=0;i<3;++i) if(converter.add(-20000,out)) assert(std::abs(out+20000)<=1);
    for (double hz : {100.0, 1000.0, 4000.0, 5000.0}) assert(std::abs(response(hz)-1)<0.01);
    for (double hz : {8000.0, 8100.0, 9000.0, 10000.0, 12000.0, 16000.0, 20000.0, 23900.0}) assert(response(hz)<0.001);
    std::puts("Wake search, blink/touch coexistence, audio continuity and FIR tests passed");
}
