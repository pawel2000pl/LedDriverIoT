#pragma once

#include "common_types.h"
#include "lib/ArduinoJson/ArduinoJson.h"

namespace animations {

    // Modifiers applied on top of the running animation; changes take effect immediately.
    struct Scaling {
        fixed32_c speed;                // speed of the whole animation (fade-in and duration), 0.1 .. 5
        fixed32_c transition_balance;   // -1 .. 1; < 0 moves a part of the fade-in to the duration, > 0 a part of the duration to the fade-in
        ColorChannels color_randomness; // per channel scale of color_randomness, 0 .. 5
    };

    // everything at 1
    inline constexpr Scaling default_scaling = {fixed32_c(1), fixed32_c(0), {fixed32_c(1), fixed32_c(1), fixed32_c(1), fixed32_c(1)}};
    // speeds at 1, no randomness
    inline constexpr Scaling stopped_scaling = {fixed32_c(1), fixed32_c(0), {fixed32_c(0), fixed32_c(0), fixed32_c(0), fixed32_c(0)}};

    void init();
    void checkTimer();

    bool startAnimation(unsigned id, bool checkMinimum = true, const ColorChannels* baseColor = nullptr);
    void startAnimationFromJson(const JsonVariantConst animationSequence, bool checkMinimum = true, const ColorChannels* baseColor = nullptr);
    void startBuiltinAnimation(const Scaling& scaling);
    void stopAnimation();

    Scaling getScaling();
    void setScaling(const Scaling& scaling);
    void setSpeedScale(fixed32_c value);
    void setTransitionBalance(fixed32_c value);
    void setColorRandomnessScale(const ColorChannels& value);

    Scaling scalingFromJson(const JsonVariantConst source);
    void scalingToJson(const Scaling& scaling, JsonVariant destination);

}
