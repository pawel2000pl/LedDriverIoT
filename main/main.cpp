#include <Arduino.h>

#include "src/logs.h"
#include "src/wifi.h"
#include "src/knobs.h"
#include "src/animations.h"
#include "src/server.h"
#include "src/modules.h"
#include "src/threads_mgr.h"
#include "src/ledc_driver.h"
#include "src/temperature.h"
#include "src/statistics.h"
#include "src/setup_wizard.h"
#include "src/configuration.h"
#include "src/default_color.h"
#include "src/hardware_configuration.h"
#include "src/time64.h"
#include "src/endpoints/initialization.h"

#define RESET_CONF_TIME 10000
#define RARE_CHECKS_INTERVAL (15000)

// 64-bit milliseconds (millis64()); 0 = the reset pin is not held
std::uint64_t reset_timer = 0;


void resetConfiguration() {
    configuration::resetConfiguration();
    modules::updateModules();
}


void checkReset() {
    if (digitalRead(hardware::configuration->resetPin) == 0) {
        if (reset_timer == 0)
            reset_timer = millis64();
        else if (millis64() - reset_timer >= RESET_CONF_TIME) {
            configuration::resetConfiguration();
            ESP.restart();
        }
    } else
        reset_timer = 0;
}


void setup() {
    delay(50); // await for stable voltage
    logs::initSerial();
    logs::logger.println("Initialization");
    hardware::detectHardware();
    temperature::init();
    temperature::block_until_is_ok();
    configuration::init();
    ledc::init();
    modules::updateModules();
    wifi::fastInit();
    knobs::init();
    animations::init();
    threads_mgr::attachTimer();
    endpoints::configureServer();
    default_color::setDefaultColor();
}

std::uint64_t rareChecksTime = 0;

void loop() {

    if (wifi::connected()) {
        const unsigned long t_start = millis();
        for (int i = 0; i < 64 && millis() - t_start < 2000; i++) {
            const bool busy = server::loop();
            if (!server::resetQueryFlag() && !busy) break;
            delay(5);
        }
    }

    modules::execTaskQueue();
    setup_wizard::checkWatchdog();
    checkReset();

    if (rareChecksTime == 0 || millis64() - rareChecksTime > RARE_CHECKS_INTERVAL) {
        wifi::checkConnection();
        if (temperature::check().tooHot()) ESP.restart();
        statistics::sample(true);
        rareChecksTime = millis64();
    }

    delay(20);
}

