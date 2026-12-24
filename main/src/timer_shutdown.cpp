#include <Arduino.h>
#include <algorithm>
#include <mutex>

#include "timer_shutdown.h"
#include "inputs.h"
#include "common_types.h"
#include "outputs.h"
#include "json_utils.h"
#include "time64.h"

namespace timer_shutdown {

    // Fades the light out during the last fade_out_time before off_time, then keeps it off until reset().
    // The methods are called from the loop task, the knobs thread and the shutdown thread. The mutex is needed also because
    // a 64-bit value is written as two 32-bit words on the ESP32-C3: a torn read of off_time could start the fade-out.
    // Only updateConfiguration() writes the fields directly (the threads are paused then).
    struct FadeOutTimer {

        std::mutex mux;
        std::uint64_t fade_out_time = 0;  // milliseconds
        std::uint64_t off_time = 0;       // millis64() at which the light is completely off
        fixed32_c scaling = 1;
        // booleans at the end due to padding
        bool enabled = false;
        bool fading_out = false;          // stays true when the light is already off


        // Restores the full brightness and starts a new countdown (if enabled); time_to_off includes the fade-out
        void reset(bool enable, std::uint64_t time_to_off = 0) {
            std::lock_guard<std::mutex> guard(mux);
            enabled = enable;
            off_time = millis64() + time_to_off;
            fading_out = false;
            scaling = 1;
        }


        // Milliseconds left until the light is completely off; 0 - already off or not enabled
        std::uint64_t remaining() {
            std::lock_guard<std::mutex> guard(mux);
            const std::uint64_t ctime = millis64();
            return enabled && ctime < off_time ? off_time - ctime : 0;
        }


        // Returns the current brightness scaling. When the timer is disabled during the fade-out, the scaling stays
        // as it is until reset().
        fixed32_c check() {
            std::lock_guard<std::mutex> guard(mux);
            if (!enabled) return scaling;

            const std::uint64_t ctime = millis64();
            if (ctime >= off_time) {
                fading_out = true;
                scaling = 0;
                if (ctime - off_time < 1000)
                    inputs::source_control = inputs::scNone;
            } else if (off_time - ctime < fade_out_time) {
                fading_out = true;
                const fixed64 fade_part = fixed64::fraction(off_time - ctime, fade_out_time);
                scaling = fade_part * fade_part;
            } else {
                fading_out = false;
                scaling = 1;
            }
            return scaling;
        }

    };


    // Emergency shutdown for a light that someone forgot to turn off, restarted by every user action
    FadeOutTimer auto_shutdown;
    std::uint64_t auto_shutdown_timeout = 21600000;  // milliseconds, without the fade-out

    // Countdown started by the user on the main page, not saved in the configuration
    FadeOutTimer sleep_timer;


    static void resetAutoShutdown() {
        auto_shutdown.reset(auto_shutdown.enabled, auto_shutdown_timeout + auto_shutdown.fade_out_time);
    }


    void updateConfiguration(const JsonVariantConst configuration) {
        const auto channels = configuration["channels"];
        // seconds -> milliseconds
        auto_shutdown.enabled = channels["autoShutdown"]["enabled"].as<bool>();
        auto_shutdown.fade_out_time = jsonConstrained<std::uint64_t>(channels["autoShutdown"]["fadeOutTime"], 0, 7200) * 1000;
        auto_shutdown_timeout = jsonConstrained<std::uint64_t>(channels["autoShutdown"]["timeout"], 1, 31536000) * 1000;
        sleep_timer.fade_out_time = jsonConstrained<std::uint64_t>(channels["sleepTimer"]["fadeOutTime"], 0, 600) * 1000;
        // Saving the configuration must not turn on a light that has already been faded out (or is fading out)
        if (!auto_shutdown.fading_out)
            resetAutoShutdown();
    }


    // The sleep timer keeps counting down, unless the light is already fading out or off - then it is turned off
    void resetTimer() {
        resetAutoShutdown();
        if (sleep_timer.fading_out)
            sleep_timer.reset(false);
    }


    void setSleepTimer(std::uint32_t seconds) {
        resetTimer();
        sleep_timer.reset(seconds > 0, std::max<std::uint64_t>(seconds * 1000ull, sleep_timer.fade_out_time));
    }


    std::uint32_t getSleepTimer() {
        return (sleep_timer.remaining() + 999) / 1000;
    }


    // The output itself is written by the animation thread
    void checkTimer() {
        outputs::setFadeoutScaling(auto_shutdown.check() * sleep_timer.check());
    }

}
