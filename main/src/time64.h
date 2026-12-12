#pragma once

#include <esp_timer.h>
#include <cstdint>

inline std::uint64_t millis64() {
    return (std::uint64_t)(esp_timer_get_time() / 1000);
}

inline std::uint64_t micros64() {
    return (std::uint64_t)(esp_timer_get_time());
}
