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
            jsonFixed32(defaultColorJson["hue"], 0, 1),
            jsonFixed32(defaultColorJson["saturation"], 0, 1),
            jsonFixed32(defaultColorJson["value"], 0, 1),
            jsonFixed32(defaultColorJson["white"], 0, 1)
        };
        // -1 - no animation
        defaultAnimation = jsonConstrained<int>(channelsJson["defaultAnimation"], -1, 63);
        defaultAnimationScaling = animations::scalingFromJson(channelsJson["defaultAnimationScaling"]);
    }


    void setDefaultColor() {
        const ColorChannels baseColor = inputs::prepareHSVW(defaultColor[0], defaultColor[1], defaultColor[2], defaultColor[3]);
        if (enableDefaultColor) {
            inputs::source_control = inputs::scWeb;
            outputs::setColor(baseColor);
        }
        const inputs::SourceControl source_control = inputs::source_control;
        if (defaultAnimation >= 0)
            animations::startAnimation(defaultAnimation, false, enableDefaultColor ? &baseColor : nullptr);
        animations::setScaling(defaultAnimationScaling);        
        inputs::source_control = source_control;
        timer_shutdown::resetTimer();
    }


}