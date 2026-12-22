#pragma once
#include <cstdint>
#include <hal/ledc_types.h>

#include "lib/fixedpoint/fixedpoint.h"

#define LEDC_TIMER              LEDC_TIMER_0
#define LEDC_MODE               LEDC_LOW_SPEED_MODE
#define LEDC_DUTY_RES           LEDC_TIMER_11_BIT
#define LEDC_PERIOD             (1 << (int)LEDC_TIMER_11_BIT)

namespace ledc {

    void init(void);
    void checkNewFrequency(unsigned freq);
    // Both return the applied duty (0 .. LEDC_PERIOD-1)
    uint32_t setChannel(int gpio, unsigned channel, fixed64 value, fixed64 phase=0, bool invert=0);
    uint32_t setChannelDuty(int gpio, unsigned channel, uint32_t duty, int hpoint=0, bool invert=0);
    fixed64 addGateLoadingTime(fixed64 value, fixed64 loadingTime);

}
