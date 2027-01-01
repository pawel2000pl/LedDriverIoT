#include "main_page.h"

#include <Arduino.h>

#include "../json_utils.h"
#include "../lib/ArduinoJson/ArduinoJson.h"

#include "../server.h"
#include "../inputs.h"
#include "../modules.h"
#include "../animations.h"
#include "../common_types.h"
#include "../timers.h"

namespace endpoints {

    static void wakeUpTimerToJson(JsonVariant destination) {
        const timers::WakeUpSettings settings = timers::getWakeUpTimer();
        destination["enabled"] = settings.enabled;
        destination["time"] = settings.time;
        destination["duration"] = settings.duration;
        destination["value"] = settings.value;
        destination["white"] = settings.white;
    }


    /* Everything the main page needs when it is (re)opened, in one response:
       the color (in the web color space), the animation modifiers, the timers and the SHA of the resources (client app update check).
       The server handles requests one after another, so one request is much faster than several. */
    void getMainPageState(HTTPRequest* req, HTTPResponse* res) {
        JsonDocument data;
        const ColorChannels channels = inputs::getAuto(modules::webColorSpace);
        JsonArray color = data["color"].to<JsonArray>();
        for (const auto& channel : channels)
            color.add(channel);
        animations::scalingToJson(animations::getScaling(), data["animationScaling"].to<JsonObject>());
        data["sleepTimer"] = timers::getSleepTimer();
        wakeUpTimerToJson(data["wakeUpTimer"].to<JsonObject>());
        data["resources_sha"] = RESOURCES_SHA1;
        server::sendJson(res, data, 512);
    }


    // POST seconds until the light is off, including the fade-out (schema "sleep-timer", 0 turns the timer off);
    // responds with the time that has really been set
    void setSleepTimer(HTTPRequest* req, HTTPResponse* res) {
        JsonDocument data;
        if (!server::readJson(req, res, data, "sleep-timer")) return;
        timers::setSleepTimer(jsonConstrained<std::uint32_t>(data, 0, 7200));
        JsonDocument response;
        response.set(timers::getSleepTimer());
        server::sendJson(res, response, 32);
    }


    // POST {enabled, time, duration, value, white} (schema "wake-up-timer", all fields are required), time - seconds until
    // the beginning of the brightening. The device does not know the current time, the page calculates it.
    // Responds with the settings, like "wakeUpTimer" of the main page state.
    void setWakeUpTimer(HTTPRequest* req, HTTPResponse* res) {
        JsonDocument data;
        if (!server::readJson(req, res, data, "wake-up-timer")) return;
        timers::WakeUpSettings settings;
        settings.enabled = data["enabled"].as<bool>();
        settings.time = jsonConstrained<std::int32_t>(data["time"], 0, 90000);
        settings.duration = jsonConstrained<std::uint32_t>(data["duration"], 0, 1800);
        settings.value = jsonFixed32(data["value"], 0, 1);
        settings.white = jsonFixed32(data["white"], 0, 1);
        timers::setWakeUpTimer(settings);
        JsonDocument response;
        wakeUpTimerToJson(response.to<JsonObject>());
        server::sendJson(res, response, 192);
    }

}
