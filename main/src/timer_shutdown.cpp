#include <Arduino.h>

#include "timer_shutdown.h"
#include "inputs.h"
#include "common_types.h"
#include "outputs.h"
#include "json_utils.h"
#include "time64.h"

namespace timer_shutdown {

    // Written by resetTimer() from the loop task and the knobs thread, read by the shutdown thread.
    // A 64-bit value is written as two 32-bit words on the ESP32-C3, so it is accessed only through
    // getShutdownTime()/setShutdownTime() - a torn read could give a time in the past and start the fade-out.
    std::uint64_t shutdown_time = 0;
    portMUX_TYPE shutdown_time_mux = portMUX_INITIALIZER_UNLOCKED;
    std::uint64_t timeout_value = 21600000;
    std::uint64_t fade_out_time = 10000;
    bool fading_out = false;
    bool timer_shutdown_enabled = false;


    static std::uint64_t getShutdownTime() {
        portENTER_CRITICAL(&shutdown_time_mux);
        const std::uint64_t result = shutdown_time;
        portEXIT_CRITICAL(&shutdown_time_mux);
        return result;
    }


    static void setShutdownTime(std::uint64_t value) {
        portENTER_CRITICAL(&shutdown_time_mux);
        shutdown_time = value;
        portEXIT_CRITICAL(&shutdown_time_mux);
    }


    void updateConfiguration(const JsonVariantConst configuration) {
        const auto auto_shutdown = configuration["channels"]["autoShutdown"];
        timer_shutdown_enabled = auto_shutdown["enabled"].as<bool>();
        // seconds -> milliseconds
        timeout_value = jsonConstrained<std::uint64_t>(auto_shutdown["timeout"], 1, 31536000) * 1000;
        fade_out_time = jsonConstrained<std::uint64_t>(auto_shutdown["fadeOutTime"], 0, 7200) * 1000;
        // Saving the configuration must not turn on a light that has already been faded out (or is fading out)
        if (!fading_out)
            resetTimer();
    }


    void resetTimer() {
        setShutdownTime(millis64() + timeout_value);
        fading_out = false;
        outputs::setFadeoutScaling(1);
    }


    // The output itself is written by the animation thread
    void checkTimer() {
        if (!timer_shutdown_enabled) return;

        const std::uint64_t ctime = millis64();
        const std::uint64_t stime = getShutdownTime();

        if (ctime > stime) {
            fading_out = true;
            std::uint64_t diff = ctime - stime;
            if (diff < fade_out_time) {
                fixed64 fade_part = fixed64::fraction(fade_out_time - diff, fade_out_time);
                outputs::setFadeoutScaling(fade_part * fade_part);
            } else if (diff < fade_out_time + 1000) {
                inputs::source_control = inputs::scNone;
                outputs::setFadeoutScaling(0);
            }
        } else {
            fading_out = false;
            outputs::setFadeoutScaling(1);
        }
    }

}
