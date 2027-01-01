#include <Arduino.h>
#include <algorithm>
#include <mutex>

#include "timers.h"
#include "inputs.h"
#include "common_types.h"
#include "outputs.h"
#include "json_utils.h"
#include "time64.h"

namespace timers {

    // A countdown that ends with a gradual change of the brightness: it lasts fade_time and ends at end_time.
    // The timer only tells the progress of the change, checkTimer() applies it.
    struct BrightnessTimer {

        std::uint64_t fade_time = 0;  // milliseconds
        std::uint64_t end_time = 0;   // millis64() at which the change is finished
        bool enabled = false;


        // Starts a new countdown (if enabled); time_to_end includes the change of the brightness
        void reset(bool enable, std::uint64_t time_to_end = 0) {
            enabled = enable;
            end_time = millis64() + time_to_end;
        }


        // Also true after the change is finished, until the timer is reset or disabled
        bool isFading(const std::uint64_t ctime) const {
            return enabled && (ctime >= end_time || end_time - ctime < fade_time);
        }


        // Progress of the change: 0 - it has not started yet (or the timer is disabled), 1 - finished
        fixed32_c check(const std::uint64_t ctime) const {
            if (!isFading(ctime)) return 0;
            if (ctime >= end_time) return 1;
            return fixed64::fraction(fade_time - (end_time - ctime), fade_time);
        }

    };


    // Guards everything below. The functions are called from the loop task, the knobs thread and the timers thread;
    // a 64-bit value is written as two 32-bit words on the ESP32-C3, and checkTimer() must not write the brightness
    // after resetTimer() has returned (the caller sets a new color then).
    std::mutex mux;

    // Only one timer works at a time, in the order of the priority:
    // 1. Brightens the light up once, slowly, from a time set on the main page. Not saved in the configuration
    BrightnessTimer wake_up_timer{.fade_time = 1800000};
    // 2. Countdown started by the user on the main page, not saved in the configuration
    BrightnessTimer sleep_timer;
    // 3. Emergency shutdown for a light that someone forgot to turn off, restarted by every user action
    BrightnessTimer auto_shutdown;
    std::uint64_t auto_shutdown_timeout = 21600000;  // milliseconds, without the fade-out

    // Brightness at the end of the wake-up
    fixed32_c wake_up_value = 1;
    fixed32_c wake_up_white = 1;

    // The timer that is changing the brightness now (or has already turned the light off), nullptr - none
    BrightnessTimer* active_timer = nullptr;
    // Brightness at the beginning of this change
    fixed32_c initial_value = 0;
    fixed32_c initial_white = 0;


    // The functions below (static) are called with mux locked

    static void resetAutoShutdown() {
        auto_shutdown.reset(auto_shutdown.enabled, auto_shutdown_timeout + auto_shutdown.fade_time);
    }


    // Ends the current change of the brightness. A fade-out is undone, a wake-up leaves the light as it is.
    static void cancelActiveTimer() {
        if (active_timer == nullptr) return;
        if (active_timer == &wake_up_timer)
            wake_up_timer.enabled = false;
        else
            outputs::setBrightness(initial_value, initial_white);
        if (active_timer == &sleep_timer)
            sleep_timer.enabled = false;
        active_timer = nullptr;
    }


    static void handleUserAction() {
        cancelActiveTimer();
        resetAutoShutdown();
    }


    static BrightnessTimer& selectTimer(const std::uint64_t ctime) {
        if (wake_up_timer.isFading(ctime)) return wake_up_timer;
        if (sleep_timer.enabled) return sleep_timer;
        return auto_shutdown;
    }


    void updateConfiguration(const JsonVariantConst configuration) {
        std::lock_guard<std::mutex> guard(mux);
        const auto channels = configuration["channels"];
        // seconds -> milliseconds
        auto_shutdown.enabled = channels["autoShutdown"]["enabled"].as<bool>();
        auto_shutdown.fade_time = jsonConstrained<std::uint64_t>(channels["autoShutdown"]["fadeOutTime"], 0, 7200) * 1000;
        auto_shutdown_timeout = jsonConstrained<std::uint64_t>(channels["autoShutdown"]["timeout"], 1, 31536000) * 1000;
        sleep_timer.fade_time = jsonConstrained<std::uint64_t>(channels["sleepTimer"]["fadeOutTime"], 0, 600) * 1000;
        // Saving the configuration must not turn on a light that has already been faded out (or is fading out)
        if (active_timer != &auto_shutdown)
            resetAutoShutdown();
    }


    // The sleep timer keeps counting down, unless the light is already fading out or off - then it is turned off
    void resetTimer() {
        std::lock_guard<std::mutex> guard(mux);
        handleUserAction();
    }


    void setSleepTimer(std::uint32_t seconds) {
        std::lock_guard<std::mutex> guard(mux);
        handleUserAction();
        sleep_timer.reset(seconds > 0, std::max<std::uint64_t>(seconds * 1000ull, sleep_timer.fade_time));
    }


    std::uint32_t getSleepTimer() {
        std::lock_guard<std::mutex> guard(mux);
        const std::uint64_t ctime = millis64();
        if (!sleep_timer.enabled || ctime >= sleep_timer.end_time) return 0;
        return (sleep_timer.end_time - ctime + 999) / 1000;
    }


    // Not a user action: setting the wake-up in the evening must not turn on a light that has been faded out
    void setWakeUpTimer(const WakeUpSettings& settings) {
        std::lock_guard<std::mutex> guard(mux);
        if (active_timer == &wake_up_timer)
            handleUserAction();
        wake_up_value = settings.value;
        wake_up_white = settings.white;
        wake_up_timer.fade_time = settings.duration * 1000ull;
        wake_up_timer.reset(settings.enabled, std::max<std::int32_t>(settings.time, 0) * 1000ull + wake_up_timer.fade_time);
    }


    WakeUpSettings getWakeUpTimer() {
        std::lock_guard<std::mutex> guard(mux);
        WakeUpSettings settings;
        settings.enabled = wake_up_timer.enabled;
        settings.duration = wake_up_timer.fade_time / 1000;
        settings.value = wake_up_value;
        settings.white = wake_up_white;
        // end_time = 0: it has not been set since boot
        if (wake_up_timer.end_time == 0)
            return settings;
        const std::int64_t left = (std::int64_t)(wake_up_timer.end_time - wake_up_timer.fade_time) - (std::int64_t)millis64();
        settings.time = (left + (left < 0 ? -500 : 500)) / 1000;
        return settings;
    }


    // The output itself is written by the animation thread
    void checkTimer() {
        std::lock_guard<std::mutex> guard(mux);
        const std::uint64_t ctime = millis64();
        BrightnessTimer& timer = selectTimer(ctime);

        if (active_timer != &timer) {
            if (!timer.isFading(ctime)) return;
            active_timer = &timer;
            const ColorChannels color = outputs::getColor();
            initial_value = color[2];
            initial_white = color[3];
            // otherwise the noise of the knobs would overwrite the brightness
            inputs::source_control = inputs::scTimer;
            if (&timer == &wake_up_timer)
                sleep_timer.enabled = false;
        }

        // The auto shutdown disabled in the configuration during the fade-out: the brightness stays as it is until resetTimer()
        if (!timer.enabled) return;

        const fixed32_c progress = timer.check(ctime);
        if (&timer == &wake_up_timer) {
            const fixed32_c scale = progress * progress;
            outputs::setBrightness(
                std::max<fixed32_c>(initial_value, wake_up_value * scale),
                std::max<fixed32_c>(initial_white, wake_up_white * scale)
            );
            if (progress == 1)
                handleUserAction();  // turns the wake-up off; the auto shutdown was ignored and starts again
        } else {
            const fixed32_c scale = (1 - progress) * (1 - progress);
            outputs::setBrightness(initial_value * scale, initial_white * scale);
        }
    }

}
