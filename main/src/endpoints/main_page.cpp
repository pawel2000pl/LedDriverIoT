#include "main_page.h"

#include <Arduino.h>

#include "../json_utils.h"
#include "../lib/ArduinoJson/ArduinoJson.h"

#include "../server.h"
#include "../inputs.h"
#include "../modules.h"
#include "../animations.h"
#include "../common_types.h"
#include "../timer_shutdown.h"

namespace endpoints {

    /* Everything the main page needs when it is (re)opened, in one response:
       the color (in the web color space), the animation modifiers, the sleep timer and the SHA of the resources (client app update check).
       The server handles requests one after another, so one request is much faster than three. */
    void getMainPageState(HTTPRequest* req, HTTPResponse* res) {
        JsonDocument data;
        const ColorChannels channels = inputs::getAuto(modules::webColorSpace);
        JsonArray color = data["color"].to<JsonArray>();
        for (const auto& channel : channels)
            color.add(channel);
        animations::scalingToJson(animations::getScaling(), data["animationScaling"].to<JsonObject>());
        data["sleepTimer"] = timer_shutdown::getSleepTimer();
        data["resources_sha"] = RESOURCES_SHA1;
        server::sendJson(res, data, 512);
    }


    // POST seconds until the light is off, including the fade-out (schema "sleep-timer", 0 turns the timer off);
    // responds with the time that has really been set
    void setSleepTimer(HTTPRequest* req, HTTPResponse* res) {
        JsonDocument data;
        if (!server::readJson(req, res, data, "sleep-timer")) return;
        timer_shutdown::setSleepTimer(jsonConstrained<std::uint32_t>(data, 0, 7200));
        JsonDocument response;
        response.set(timer_shutdown::getSleepTimer());
        server::sendJson(res, response, 32);
    }

}
