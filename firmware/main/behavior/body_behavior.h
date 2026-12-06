#pragma once
#include <cstdint>
#include "automatic_blink.h"

namespace utsushimi {
// 時間は秒。5項目の初期値は身体反応仕様書に対応する。
struct BehaviorParameters {
    float blink_interval = 5;
    float blink_duration = 0.150f;
    float comfort_decay_time = 20;
    float petting_sensitivity = 0.35f;
    float holding_sensitivity = 0.02f;
    bool valid() const;
};
struct BodyState { float valence = 0; };
enum class BodyEvent { touch_started, touch_ended, petting_detected, wake_word_detected };
struct Stimulus { bool holding = false; };
void update_body(BodyState &state, const Stimulus &stimulus,
                 const BehaviorParameters &params, float dt);

// 合意済みの表情仕様。振る舞いの感度調整とは分離する。
struct ExpressionSettings {
    static constexpr float enter_valence = 0.3f, exit_valence = 0.15f;
    static constexpr float normal_openness = 1.0f, comfortable_openness = 0.5f;
    static constexpr double enter_seconds = 0.250, exit_seconds = 0.400;
};
enum class ExpressionState { normal, comfortable };
// valenceのヒステリシスと有限時間の表情遷移。入力イベントや瞬きを参照しない。
class Expression {
public:
    void advance(float valence, float dt);
    ExpressionState state() const { return state_; }
    float openness() const { return openness_; }
private:
    ExpressionState state_ = ExpressionState::normal;
    float openness_ = 1, start_openness_ = 1;
    double elapsed_ = 0;
};

struct SearchSettings {
    uint64_t cooldown_us = 3000000;
    // Normalized EyeState.gaze_x, clamped to [0, 1]. Provisional geometry.
    float amplitude = 0.8f;
};
enum class DirectionGazePhase { idle, move, hold, returning };

class BodyBehavior {
public:
    explicit BodyBehavior(RandomSource random, BehaviorParameters params = {}, SearchSettings search = {});
    // 同一タスクから呼ぶ。イベントは現在のモデル時刻で適用する。
    void input(BodyEvent event);
    bool wake_gaze(bool direction_valid, float angle_deg);
    // 身体・表情・瞬きは内部10ms刻み、1回100msまで。超過時間は捨てる。
    // 視線反射は制限前の経過時間で進める。
    // trueなら時間を制限した。待機・動的確保はしない。
    bool advance(uint64_t elapsed_us);
    const BodyState &state() const { return state_; }
    const Stimulus &stimulus() const { return stimulus_; }
    const BehaviorParameters &parameters() const { return params_; }
    // 不正設定を既定値に戻したことを呼び出し側が検出できる。
    bool used_default_parameters() const { return used_default_parameters_; }
    float expression_openness() const { return expression_.openness(); }
    float blink_openness() const { return movement_.openness(now_us_); }
    // 瞳半径単位の上下変位。負が上。描画座標への変換は呼び出し側で行う。
    float touch_gaze_offset() const;
    float search_gaze_x() const;
    float gaze_x() const;
    float direction_target_x() const { return direction_target_; }
    DirectionGazePhase direction_phase() const;
    static constexpr uint64_t direction_duration_us = 3000000;
    bool searching() const { return search_elapsed_us_ < 1000000; }
    uint64_t search_count() const { return search_count_; }
    uint64_t now_us() const { return now_us_; }
    uint64_t action_count() const { return movement_.action_count(); }
    uint64_t double_count() const { return movement_.double_count(); }
    uint64_t last_start_us() const { return movement_.last_start_us(); }
    uint64_t refractory_until_us() const { return movement_.refractory_until_us(); }
private:
    void step();
    RandomSource search_random_;
    SearchSettings search_settings_;
    uint64_t search_elapsed_us_ = 1000000, cooldown_remaining_us_ = 0, search_count_ = 0;
    float search_direction_ = 1, return_start_ = 0;
    uint64_t direction_elapsed_us_ = direction_duration_us;
    float direction_start_ = 0, direction_target_ = 0;
    BehaviorParameters params_;
    bool used_default_parameters_;
    BodyState state_;
    Stimulus stimulus_;
    Expression expression_;
    AutomaticBlink movement_;
    // 完了値で飽和。瞬き・身体積分の休止時間制限とは独立。
    uint64_t gaze_elapsed_us_ = 3500000;
    float gaze_return_start_ = -0.3f;
    uint64_t pending_us_ = 0, now_us_ = 0;
};
} // namespace utsushimi
