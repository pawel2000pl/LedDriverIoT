#include "main_page.h"

#include <Arduino.h>

#include "../json_utils.h"
#include "../lib/ArduinoJson/ArduinoJson.h"

#include "../server.h"
#include "../inputs.h"
#include "../modules.h"
#include "../animations.h"
#include "../common_types.h"

namespace endpoints {

    /* Everything the main page needs when it is (re)opened, in one response:
       the color (in the web color space), the animation modifiers and the SHA of the resources (client app update check).
       The server handles requests one after another, so one request is much faster than three. */
    void getMainPageState(HTTPRequest* req, HTTPResponse* res) {
        JsonDocument data;
        const ColorChannels channels = inputs::getAuto(modules::webColorSpace);
        JsonArray color = data["color"].to<JsonArray>();
        for (const auto& channel : channels)
            color.add(channel);
        animations::scalingToJson(animations::getScaling(), data["animationScaling"].to<JsonObject>());
        data["resources_sha"] = RESOURCES_SHA1;
        server::sendJson(res, data, 512);
    }

}
