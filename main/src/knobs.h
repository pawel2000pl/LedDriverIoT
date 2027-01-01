#pragma once

#include <Arduino.h>
#include <array>
#include "lib/ArduinoJson/ArduinoJson.h"
#include "json_utils.h"

namespace knobs {

    void updateConfiguration(const JsonVariantConst configuration);
    void check(bool force = false);
    void checkTimer();
    void init();

    // Raw potentiometer readings (before bias, inversion and noise reduction), collected by the knobs thread.
    // Used by the setup wizard to detect the knobs, their range and their noise.
    struct RawStatistics {
        std::array<bool, 4> enabled;
        std::array<float, 4> last;
        std::array<float, 4> min;
        std::array<float, 4> max;
        std::array<float, 4> mean;
        std::array<float, 4> deviation;
        unsigned samples;
    };

    // Returns the statistics collected since the previous reset; reset = start collecting from scratch afterwards
    RawStatistics getRawStatistics(bool reset);

}
