#pragma once
#include <array>
#include <cstdint>
#include <vector>

#include "lib/ArduinoJson/ArduinoJson.h"
#include "common_types.h"
#include "json_utils.h"

std::vector<float> toFloatVector(const JsonVariantConst source);

namespace outputs {

    void updateConfiguration(const JsonVariantConst configuration);
    void writeOutput();
    void applyCurrentDistortion();
    void setColor(const ColorChannels& channels);
    // Changes only the value (HSV) and white, used by timers
    void setBrightness(fixed32_c newValue, fixed32_c newWhite);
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

    // On-time (PWM active, i.e. the LED is lit, regardless of invertOutputs) per physical output in microseconds,
    // accumulated since the previous call; also covers the direct mode. Reading and resetting is one operation, so no
    // time is lost in between. The counters are 32-bit: call it more often than every 71 minutes (see statistics::sample()).
    std::array<std::uint32_t, 4> takeOnTimes();
    // Color channel assigned to a physical output: 0..3 - red, green, blue, white; 4 - not connected
    unsigned getOutputChannel(unsigned output);

}
