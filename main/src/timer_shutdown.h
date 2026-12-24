#pragma once

#include <cstdint>

#include "lib/ArduinoJson/ArduinoJson.h"
#include "json_utils.h"

namespace timer_shutdown {

    void checkTimer();
    // Call it after every user action
    void resetTimer();
    void updateConfiguration(const JsonVariantConst configuration);

    // Seconds until the light is completely off (including the fade-out), 0 - the sleep timer is off
    void setSleepTimer(std::uint32_t seconds);
    std::uint32_t getSleepTimer();

}
