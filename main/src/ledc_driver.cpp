#include <algorithm>
#include <array>
#include <Arduino.h>
#include <driver/ledc.h>

#include "ledc_driver.h"
#include "constrain.h"


namespace ledc {

    unsigned current_pwm_frequency = 32000;


    void init(void) {
        // Value-initialize first, so that fields added in newer ESP-IDF versions
        // (e.g. deconfigure) are zeroed without version checks or missing-initializer warnings.
        ledc_timer_config_t ledc_timer = {};
        ledc_timer.speed_mode = LEDC_MODE;
        ledc_timer.duty_resolution = LEDC_DUTY_RES;
        ledc_timer.timer_num = LEDC_TIMER;
        ledc_timer.freq_hz = current_pwm_frequency;
        ledc_timer.clk_cfg = LEDC_AUTO_CLK;
        // screw errors, it works fine
        ledc_timer_config(&ledc_timer);
    }


    void checkNewFrequency(unsigned freq) {
        if (freq >= 1000 && freq <= 32000 && freq != current_pwm_frequency) {
            current_pwm_frequency = freq;
            ledc_set_freq(LEDC_MODE, LEDC_TIMER, current_pwm_frequency);
        }
    }


    fixed64 addGateLoadingTime(fixed64 value, fixed64 loadingTime) {
        if (value == 0) return 0;
        constexpr static const fixed64 k = fixed64::fraction(1, 1000000);
        fixed64 offset = loadingTime * current_pwm_frequency * k;
        return value / (1 - offset) + offset;
    }


    struct ChannelCache {
        bool initialized = false;
        int gpio = -1;
        uint32_t duty = 0;
        int hpoint = 0;
        bool invert = false;
    };

    std::array<ChannelCache, 4> cache;

    uint32_t setChannel(int gpio, unsigned channel, fixed64 value, fixed64 phase, bool invert) {
        uint32_t duty = (uint32_t)constrain<int>(std::round(value * (LEDC_PERIOD - 1)), 0, LEDC_PERIOD - 1);
        int hpoint = constrain<int>(std::round(phase * (LEDC_PERIOD - 1)), 0, LEDC_PERIOD - 1);
        return setChannelDuty(gpio, channel, duty, hpoint, invert);
    }


    // duty and hpoint in LEDC units (0 .. LEDC_PERIOD-1)
    uint32_t setChannelDuty(int gpio, unsigned channel, uint32_t duty, int hpoint, bool invert) {
        duty = std::min<uint32_t>(duty, LEDC_PERIOD - 1);
        hpoint = constrain<int>(hpoint, 0, LEDC_PERIOD - 1);
        ChannelCache& cached = cache[channel];
        if (cached.initialized && cached.gpio == gpio && cached.invert == invert) {
            // Only the duty / phase changed - a cheap update applied at the start of the next PWM period
            if (cached.duty == duty && cached.hpoint == hpoint)
                return duty;
            cached.duty = duty;
            cached.hpoint = hpoint;
            ledc_set_duty_with_hpoint(LEDC_MODE, (ledc_channel_t)channel, duty, hpoint);
            ledc_update_duty(LEDC_MODE, (ledc_channel_t)channel);
            return duty;
        }
        cached.gpio = gpio;
        cached.hpoint = hpoint;
        cached.duty = duty;
        cached.invert = invert;
        cached.initialized = true;
        // Full configuration (GPIO routing, inversion) only for the first call or when the pin setup changes.
        // Value-initialize first (see init()); fields not set here stay at their zero defaults
        ledc_channel_config_t ledc_channel = {};
        ledc_channel.gpio_num = gpio;
        ledc_channel.speed_mode = LEDC_MODE;
        ledc_channel.channel = (ledc_channel_t)channel;
        ledc_channel.timer_sel = LEDC_TIMER;
        ledc_channel.duty = duty;
        ledc_channel.hpoint = hpoint;
        ledc_channel.flags.output_invert = invert ? 1u : 0u;
        ledc_channel_config(&ledc_channel);
        return duty;
    }

}
