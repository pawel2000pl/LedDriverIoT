#include "default_color.h"
#include "common_types.h"
#include "inputs.h"
#include "outputs.h"
#include "timer_shutdown.h"
#include "animations.h"
#include "knobs.h"
#include "json_utils.h"


namespace default_color {

    bool enableDefaultColor = false;
    ColorChannels defaultColor = {0,0,0,0};
    int defaultAnimation = -1;
    animations::Scaling defaultAnimationScaling = animations::default_scaling;


    void updateConfiguration(const JsonVariantConst configuration) {
        const auto channelsJson = configuration["channels"];
        enableDefaultColor = channelsJson["defaultColorEnabled"].as<bool>();
        const auto defaultColorJson = channelsJson["defaultColor"];
        defaultColor = {
            defaultColorJson["hue"].as<fixed32_c>(),
            defaultColorJson["saturation"].as<fixed32_c>(),
            defaultColorJson["value"].as<fixed32_c>(),
            defaultColorJson["white"].as<fixed32_c>()
        };
        defaultAnimation = channelsJson["defaultAnimation"].as<int>();
        defaultAnimationScaling = animations::scalingFromJson(channelsJson["defaultAnimationScaling"]);
    }


    // The default color and the default animation are independent:
    // the animation settings are applied even when the default color is disabled.
    void setDefaultColor() {
        if (enableDefaultColor) {
            inputs::source_control = inputs::scWeb;
            inputs::setHSVW(defaultColor[0], defaultColor[1], defaultColor[2], defaultColor[3]);
        }
        const inputs::SourceControl source_control = inputs::source_control;
        // the builtin animation is already running (animations::init)
        if (defaultAnimation >= 0)
            animations::startAnimation(defaultAnimation, false);
        // starting an animation resets the scaling, so it is applied afterwards
        animations::setScaling(defaultAnimationScaling);
        // starting an animation marks the color as set from the web; keep the knobs in control
        inputs::source_control = source_control;
        timer_shutdown::resetTimer();
    }


}