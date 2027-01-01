#pragma once

#include <cstdint>

#include "lib/ArduinoJson/ArduinoJson.h"
#include "json_utils.h"
#include "common_types.h"

namespace timers {

    void checkTimer();
    // Call it on every user action, before setting a new color: it restores the brightness from before a fade-out
    void resetTimer();
    void updateConfiguration(const JsonVariantConst configuration);

    // Seconds until the light is completely off (including the fade-out), 0 - the sleep timer is off
    void setSleepTimer(std::uint32_t seconds);
    std::uint32_t getSleepTimer();

    // The light is slowly brightened up once; the hue and saturation are not changed. Lost after a restart.
    struct WakeUpSettings {
        bool enabled = false;
        std::int32_t time = 0;         // seconds until the beginning of the brightening, negative - it is in the past
        std::uint32_t duration = 1800; // seconds
        fixed32_c value = 1;           // brightness at the end (value from HSV)
        fixed32_c white = 1;
    };
    void setWakeUpTimer(const WakeUpSettings& settings);
    // After the wake-up enabled is false, the other settings are kept
    WakeUpSettings getWakeUpTimer();

}
