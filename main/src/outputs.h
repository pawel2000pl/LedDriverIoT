#pragma once
#include <array>
#include <vector>

#include "lib/ArduinoJson/ArduinoJson.h"
#include "common_types.h"
#include "json_utils.h"

std::vector<float> toFloatVector(const JsonVariantConst source);

namespace outputs {

    void updateConfiguration(const JsonVariantConst configuration);
    void writeOutput();
    void applyCurrentDistortion();
    void setFadeoutScaling(fixed32_c value);
    void setColor(const ColorChannels& channels);
    void setDistortion(const ColorChannels& channels);
    ColorChannels getColor();
    ColorChannels getDistortion();
    ColorChannels getTailoredScaling();
    ColorChannels makeDistortion(const ColorChannels& expected_color);

    // Direct mode (setup wizard): the outputs are controlled only by writeDirect(), writeOutput() does nothing.
    // Turned off by updateConfiguration().
    void setDirectMode(bool enabled);
    bool isDirectMode();
    // duty per physical output, 0 .. LEDC_PERIOD-1; no filters, scaling, gate loading time, phases nor transistor mapping
    void writeDirect(const std::array<unsigned, 4>& duty, bool invert, unsigned frequency);

}
