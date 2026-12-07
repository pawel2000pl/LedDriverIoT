#include <Arduino.h>
#include <cstdint>
#include <array>
#include <algorithm>
#include <atomic>
#include <esp_random.h>

#include "constrain.h"
#include "json_utils.h"
#include "animations.h"
#include "inputs.h"
#include "outputs.h"
#include "configuration.h"
#include "timer_shutdown.h"

namespace animations {

    constexpr const unsigned max_stages = 16;
    constexpr const unsigned max_next_stage = 16;
    // Longer gaps between ticks (e.g. while the settings are locked) are not caught up
    constexpr const std::uint32_t max_tick_ms = 100;

    constexpr const fixed32_c min_speed_scale = fixed32_c::fraction(1, 10);
    constexpr const fixed32_c max_speed_scale = 5;
    constexpr const fixed32_c max_transition_balance = 1;
    constexpr const fixed32_c max_randomness_scale = 5;


    struct AnimationStage {
        unsigned fade_in_ms;
        unsigned fade_in_randomness;
        unsigned period_ms;
        unsigned period_randomness;
        ColorChannels base_color;
        ColorChannels color_randomness;
        std::array<std::int8_t, max_next_stage> next_stages;
        std::uint8_t next_stages_size;
        bool use_white;
    };

    using StagesArray = std::array<AnimationStage, max_stages>;


    // The animation is always running; this one is used instead of "no animation".
    // With color_randomness = {0, 0, 0, 0} the output is identical to the plain color.
    constexpr const AnimationStage builtin_stage = {
        800,                        // fade_in_ms
        600,                        // fade_in_randomness
        500,                        // period_ms
        300,                        // period_randomness
        {fixed32_c(0), fixed32_c(1), fixed32_c(1), fixed32_c(1)},
        {fixed32_c::fraction(12, 100), fixed32_c::fraction(6, 100), fixed32_c::fraction(8, 100), fixed32_c(0)},
        {},                         // next_stages
        0,                          // next_stages_size - loops on itself
        true                        // use_white
    };


    // Part of a phase (0..1). A phase can last up to ~2 days, while a tick at the lowest speed
    // moves it by ~1 ms, so a lot of fraction bits are needed.
    using fixed64_p = fixedpoint<std::int64_t, std::int64_t, 40>;


    // Progress is kept as a part of the current phase and grows with the scaled speed,
    // so a change of the speed or of the transition balance applies immediately and without any jump.
    // Randomness is stored unscaled and scaled on every tick for the same reason.
    struct AnimationTransition {
        ColorChannels start_color;
        ColorChannels base_color;
        ColorChannels random_offset;
        const AnimationStage* next_stage;
        
        fixed64_p progress;
        std::uint32_t last_tick_ms;
        std::uint32_t fade_ms;
        std::uint32_t hold_ms;
        bool fading;
        bool use_white;

        void generate(const AnimationStage& stage);
        void phaseLengths(fixed32_c balance, std::uint32_t& fade, std::uint32_t& hold) const;
        ColorChannels targetColor(const ColorChannels& randomness_scale) const;
        void tick();
    };


    // Modifiers - written by the HTTP handlers, read by the animation thread (single 32-bit stores)
    fixed32_c speed_scale = 1;
    fixed32_c transition_balance = 0;
    ColorChannels randomness_scale = {fixed32_c(1), fixed32_c(1), fixed32_c(1), fixed32_c(1)};

    // State owned by the animation thread
    StagesArray loaded_stages;
    AnimationTransition current_transition;
    bool builtin_running = true;

    // Requests from other threads; the animation thread applies them before its next tick,
    // so the transition and the distortion in outputs are never modified concurrently.
    enum Request : std::uint8_t {rqNone, rqBuiltin, rqJson};
    std::atomic<std::uint8_t> pending_request{rqNone};
    StagesArray pending_stages;
    unsigned pending_stages_count = 0;
    fixed32_c pending_hue_zero = 0;
    bool pending_check_minimum = true;
    bool pending_has_base_color = false;
    ColorChannels pending_base_color = {0, 0, 0, 0};


    void AnimationTransition::generate(const AnimationStage& stage) {
        fade_ms = stage.fade_in_ms;
        if (stage.fade_in_randomness)
            fade_ms += esp_random() % (stage.fade_in_randomness + 1);
        hold_ms = stage.period_ms;
        if (stage.period_randomness)
            hold_ms += esp_random() % (stage.period_randomness + 1);
        fading = true;
        progress = 0;
        use_white = stage.use_white;
        start_color = outputs::getDistortion();
        start_color[0] = start_color[0].fmod1();
        base_color = stage.base_color;
        for (int i=0;i<4;i++) {
            const fixed32_c randomness = stage.color_randomness[i];
            random_offset[i] = 0;
            if (randomness > 0)
                random_offset[i] = fixed32_c::buf_cast((std::int32_t)(esp_random() % ((std::uint32_t)randomness.getBuf() + 1))) - (randomness >> 1);
        }
        next_stage = &stage;
        if (stage.next_stages_size)
            next_stage = &loaded_stages[stage.next_stages[esp_random() % stage.next_stages_size]];
    }


    ColorChannels AnimationTransition::targetColor(const ColorChannels& scale) const {
        ColorChannels color;
        for (int i=0;i<4;i++) {
            color[i] = base_color[i] + random_offset[i] * scale[i];
            if (i) color[i] = constrain<fixed32_c>(color[i], 0, 1);
        }
        if (!use_white) color[3] = 1;
        // hue - shorter path from the start color
        color[0] = color[0].fmod1();
        if (color[0] - start_color[0] > fixed32_c::fraction(1, 2))
            color[0] -= 1;
        else if (start_color[0] - color[0] > fixed32_c::fraction(1, 2))
            color[0] += 1;
        return color;
    }


    void AnimationTransition::phaseLengths(fixed32_c balance, std::uint32_t& fade, std::uint32_t& hold) const {
        fade = fade_ms;
        hold = hold_ms;
        if (balance < 0) {
            const std::uint32_t moved = std::min<std::int64_t>(std::round(fixed64_f(fade_ms) * -balance), fade_ms);
            fade -= moved;
            hold += moved;
        } else if (balance > 0) {
            const std::uint32_t moved = std::min<std::int64_t>(std::round(fixed64_f(hold_ms) * balance), hold_ms);
            hold -= moved;
            fade += moved;
        }
    }


    // Moves the progress of a phase by the given virtual time.
    // Returns true when the phase has finished; the time that was not used is left in time.
    static bool advance(fixed64_p& progress, fixed64_p& time, std::uint32_t length) {
        if (!length) return true;
        progress += time / length;
        if (progress < 1) {
            time = 0;
            return false;
        }
        time = (progress - 1) * length;
        return true;
    }


    void AnimationTransition::tick() {
        const std::uint32_t now = millis();
        std::uint32_t dt = now - last_tick_ms;  // unsigned difference - safe across the millis() overflow
        last_tick_ms = now;
        if (dt > max_tick_ms) dt = max_tick_ms;

        const fixed32_c balance = transition_balance;
        const ColorChannels scale = randomness_scale;
        fixed64_p time = fixed64_p(speed_scale) * dt;
        std::uint32_t fade, hold;
        phaseLengths(balance, fade, hold);

        if (fading && advance(progress, time, fade)) {
            fading = false;
            progress = 0;
        }
        if (!fading && advance(progress, time, hold)) {
            generate(*next_stage);
            phaseLengths(balance, fade, hold);
            if (fade) progress = time / fade;
        }

        ColorChannels out_color = targetColor(scale);
        if (fading && fade) {
            const fixed32_c frac = constrain<fixed32_c>(fixed32_c(progress), 0, 1);
            const fixed32_c rest = 1 - frac;
            // the hue of a gray or black color is not visible, so it is not interpolated:
            // fading to such a color keeps the start hue (it changes after the transition),
            // fading from such a color uses the target hue from the beginning
            const fixed32_c target_hue = out_color[0];
            const bool keep_hue = out_color[1] == 0 || out_color[2] == 0;
            const bool jump_hue = !keep_hue && (start_color[1] == 0 || start_color[2] == 0);
            for (int i=0;i<4;i++)
                out_color[i] = start_color[i] * rest + out_color[i] * frac;
            if (keep_hue) out_color[0] = start_color[0];
            if (jump_hue) out_color[0] = target_hue;
        }
        outputs::setDistortion(out_color);
        outputs::writeOutput();
    }


    void applyPendingRequest(std::uint8_t request) {
        if (request == rqBuiltin) {
            // baking the distortion of the builtin animation would accumulate its random deviations
            if (!builtin_running)
                outputs::applyCurrentDistortion();
            builtin_running = true;
            current_transition.generate(builtin_stage);
        } else if (request == rqJson) {
            for (unsigned i=0;i<pending_stages_count;i++)
                loaded_stages[i] = pending_stages[i];
            ColorChannels current_color = outputs::getColor();
            if (pending_has_base_color) {
                // stage hues are relative to hue_zero, so the base hue rotates and the base saturation scales the animation
                current_color = pending_base_color;
            } else {
                current_color[0] = pending_hue_zero;
                current_color[1] = 1;
            }
            if (pending_check_minimum && !current_color[2]) current_color[2] = fixed32_c::fraction(1, 10);
            if (pending_check_minimum && !current_color[3]) current_color[3] = fixed32_c::fraction(1, 10);
            outputs::makeDistortion(current_color);
            builtin_running = false;
            current_transition.generate(loaded_stages[0]);
        }
    }


    void init() {
        builtin_running = true;
        current_transition.last_tick_ms = millis();
        current_transition.generate(builtin_stage);
    }


    void checkTimer() {
        const std::uint8_t request = pending_request.load(std::memory_order_acquire);
        if (request != rqNone) {
            applyPendingRequest(request);
            pending_request.store(rqNone, std::memory_order_release);
        }
        current_transition.tick();
    }


    // The animation thread runs every 8 ms; wait for it to take the previous request
    void waitForPendingRequest() {
        for (unsigned i=0;i<50 && pending_request.load(std::memory_order_acquire) != rqNone;i++)
            delay(1);
    }


    bool startAnimation(unsigned id, bool checkMinimum, const ColorChannels* baseColor) {
        JsonDocument animations = configuration::getAnimations();
        unsigned size = animations.size();
        if (id >= size) return false;
        startAnimationFromJson(animations[id], checkMinimum, baseColor);
        return true;
    }


    void startAnimationFromJson(const JsonVariantConst animationSequence, bool checkMinimum, const ColorChannels* baseColor) {
        const JsonVariantConst stages = animationSequence["data"];
        unsigned stages_count = stages.size();
        if (stages_count > max_stages) stages_count = max_stages;
        if (!stages_count) return;
        waitForPendingRequest();
        for (unsigned i=0;i<stages_count;i++) {
            AnimationStage& stage = pending_stages[i];
            const JsonVariantConst stage_json = stages[i];
            // up to 24 h (animation-period in the schema)
            stage.fade_in_ms = jsonConstrained<unsigned>(stage_json["fade_in_ms"], 0, 86400000);
            stage.fade_in_randomness = jsonConstrained<unsigned>(stage_json["fade_in_randomness"], 0, 86400000);
            stage.period_ms = jsonConstrained<unsigned>(stage_json["period_ms"], 0, 86400000);
            stage.period_randomness = jsonConstrained<unsigned>(stage_json["period_randomness"], 0, 86400000);
            const auto base_color = stage_json["base_color"];
            for (unsigned j=0;j<4;j++)
                stage.base_color[j] = jsonFixed32(base_color[j], 0, 1);
            const auto color_randomness = stage_json["color_randomness"];
            for (unsigned j=0;j<4;j++)
                stage.color_randomness[j] = jsonFixed32(color_randomness[j], 0, 1);
            const auto next_stages = stage_json["next_stages"];
            stage.next_stages_size = next_stages.size();
            if (stage.next_stages_size > max_next_stage) stage.next_stages_size = max_next_stage;
            for (unsigned j=0;j<stage.next_stages_size;j++) {
                unsigned val = next_stages[j].as<unsigned>();
                if (val >= stages_count) val %= stages_count;
                stage.next_stages[j] = val;
            }
            stage.use_white = stage_json["use_white"].as<bool>();
        }
        const fixed32_c hue_zero = pending_stages[0].base_color[0];
        for (unsigned i=0;i<stages_count;i++)
            pending_stages[i].base_color[0] = (pending_stages[i].base_color[0] - hue_zero).fmod1();
        pending_stages_count = stages_count;
        pending_hue_zero = hue_zero;
        pending_check_minimum = checkMinimum;
        pending_has_base_color = baseColor != nullptr;
        if (baseColor) pending_base_color = *baseColor;
        setScaling(default_scaling);
        inputs::source_control = inputs::scWeb;
        timer_shutdown::resetTimer();
        pending_request.store(rqJson, std::memory_order_release);
    }


    void startBuiltinAnimation(const Scaling& scaling) {
        waitForPendingRequest();
        setScaling(scaling);
        inputs::source_control = inputs::scWeb;
        timer_shutdown::resetTimer();
        pending_request.store(rqBuiltin, std::memory_order_release);
    }


    void stopAnimation() {
        startBuiltinAnimation(stopped_scaling);
    }


    Scaling getScaling() {
        return {speed_scale, transition_balance, randomness_scale};
    }


    void setScaling(const Scaling& scaling) {
        setSpeedScale(scaling.speed);
        setTransitionBalance(scaling.transition_balance);
        setColorRandomnessScale(scaling.color_randomness);
    }


    void setSpeedScale(fixed32_c value) {
        speed_scale = constrain<fixed32_c>(value, min_speed_scale, max_speed_scale);
    }


    void setTransitionBalance(fixed32_c value) {
        transition_balance = constrain<fixed32_c>(value, -max_transition_balance, max_transition_balance);
    }


    void setColorRandomnessScale(const ColorChannels& value) {
        for (int i=0;i<4;i++)
            randomness_scale[i] = constrain<fixed32_c>(value[i], 0, max_randomness_scale);
    }


    Scaling scalingFromJson(const JsonVariantConst source) {
        Scaling scaling = default_scaling;
        if (source["speed"].is<float>())
            scaling.speed = jsonFixed32(source["speed"], (float)min_speed_scale, (float)max_speed_scale);
        if (source["transitionBalance"].is<float>())
            scaling.transition_balance = jsonFixed32(source["transitionBalance"], -(float)max_transition_balance, (float)max_transition_balance);
        const JsonVariantConst randomness = source["colorRandomness"];
        for (unsigned i=0;i<4;i++)
            if (randomness[i].is<float>())
                scaling.color_randomness[i] = jsonFixed32(randomness[i], 0, (float)max_randomness_scale);
        return scaling;
    }


    void scalingToJson(const Scaling& scaling, JsonVariant destination) {
        destination["speed"] = scaling.speed;
        destination["transitionBalance"] = scaling.transition_balance;
        JsonArray randomness = destination["colorRandomness"].to<JsonArray>();
        for (unsigned i=0;i<4;i++)
            randomness.add(scaling.color_randomness[i]);
    }

}
