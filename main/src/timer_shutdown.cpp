#include <esp_timer.h>

#include "timer_shutdown.h"
#include "inputs.h"
#include "common_types.h"
#include "outputs.h"
#include "json_utils.h"

namespace timer_shutdown {

    std::uint64_t shutdown_time = 0;
    std::uint64_t timeout_value = 21600000;
    std::uint64_t fade_out_time = 10000;
    bool fading_out = false;
    bool timer_shutdown_enabled = false;


    // 64-bit milliseconds since boot - unlike millis() it does not overflow after 49.7 days
    static std::uint64_t millis64() {
        return (std::uint64_t)(esp_timer_get_time() / 1000);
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
        shutdown_time = millis64() + timeout_value;
        fading_out = false;
        outputs::setFadeoutScaling(1);
    }


    // The output itself is written by the animation thread
    void checkTimer() {
        if (!timer_shutdown_enabled) return;

        std::uint64_t ctime = millis64();

        if (ctime > shutdown_time) {
            fading_out = true;
            std::uint64_t diff = ctime - shutdown_time;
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
