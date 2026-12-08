#include "colors.h"

#include <list>
#include <string>
#include <Arduino.h>

#include "../lib/ArduinoJson/ArduinoJson.h"

#include "../server.h"
#include "../inputs.h"
#include "../modules.h"
#include "../constrain.h"
#include "../common_types.h"
#include "../configuration.h"
#include "../timer_shutdown.h"
#include "../lib/esp32_https_server/HTTPURLEncodedBodyParser.hpp"

namespace endpoints {

    int fixedpointFilter15(fixed32_c x) {
        return (int)std::round(x * 15);
    };

    // ?colorspace=hsv|hsl|rgb|raw, the web color space of the configuration by default
    static String requestColorspace(HTTPRequest* req) {
        std::string colorspace = "";
        return req->getParams()->getQueryParameter("colorspace", colorspace) ? String(colorspace.c_str()) : modules::webColorSpace;
    }


    static void colorToJson(const ColorChannels& color, JsonDocument& destination) {
        JsonArray array = destination.to<JsonArray>();
        for (const fixed32_c& channel: color)
            array.add(channel);
    }


    static void sendColor(HTTPResponse* res, const String& colorspace) {
        JsonDocument data;
        colorToJson(inputs::getAuto(colorspace), data);
        server::sendJson(res, data, 128);
    }


    void getColors(HTTPRequest* req, HTTPResponse* res) {
        sendColor(res, requestColorspace(req));
    }


    // POST [4 channels 0..1] in the color space (schema "color-channels"); responds with the current color like GET
    void setColors(HTTPRequest* req, HTTPResponse* res) {
        const String colorspace = requestColorspace(req);
        // missing channels keep their current values
        JsonDocument current;
        colorToJson(inputs::getAuto(colorspace), current);
        JsonDocument data;
        if (!server::readJson(req, res, data, "color-channels", current)) return;
        // validated - constrain only for values that passed the range check after rounding to float
        ColorChannels color;
        for (int i=0;i<4;i++)
            color[i] = constrain<fixed32_c>(data[i].as<fixed32_c>(), 0, 1);
        inputs::setAuto(colorspace, color);
        inputs::source_control = inputs::scWeb;
        timer_shutdown::resetTimer();
        sendColor(res, colorspace);
    }


    void simpleMode(HTTPRequest* req, HTTPResponse* res) {
        if (req->getMethod() == "POST") {
            ColorChannels channels = {0, 0, 0, 0};
            httpsserver::HTTPURLEncodedBodyParser parser(req);
            while(parser.nextField()) {
                std::string name = parser.getFieldName();
                char buffer[16];
                unsigned size = parser.read((unsigned char*)buffer, 16);
                if (!size) continue;
                buffer[size] = 0;
                fixed32_c value = constrain<fixed64>(fixed64::fromCharBuf(buffer)/15, 0, 1);
                if (name == "ch0") channels[0] = value;
                if (name == "ch1") channels[1] = value;
                if (name == "ch2") channels[2] = value;
                if (name == "ch3") channels[3] = value;
            }
            inputs::source_control = inputs::scWeb;
            timer_shutdown::resetTimer();
            inputs::setAuto(modules::webColorSpace, channels);
        }
        const char* templateStr = (const char*)simple_template_html_data;
        const char* colorspaces[] = {"hsv", "hsl", "rgb"};
        const char* channels[][4] = {{"hue", "saturation", "value", "white"}, {"hue", "saturation", "lightness", "white"}, {"red", "green", "blue", "white"}};
        const char** channelsInCurrentColorspace = channels[0];
        String destColorspace = modules::webColorSpace;
        for (int i=0;i<3;i++)
            if (destColorspace == colorspaces[i])
                channelsInCurrentColorspace = channels[i];
        ColorChannels filteredChannels = inputs::getAuto(modules::webColorSpace);
        char* render_buffer = new char[simple_template_html_size+256];
        int size = sprintf(
            render_buffer, templateStr,
            modules::colorKnobEnabled ? "" : "display: none;",
            channelsInCurrentColorspace[0],
            fixedpointFilter15(filteredChannels[0]),
            channelsInCurrentColorspace[1],
            fixedpointFilter15(filteredChannels[1]),
            channelsInCurrentColorspace[2],
            fixedpointFilter15(filteredChannels[2]),
            modules::whiteKnobEnabled ? "" : "display: none;",
            channelsInCurrentColorspace[3],
            fixedpointFilter15(filteredChannels[3])
        );
        render_buffer[size] = 0;
        char size_str[24];
        res->setHeader("Cache-Control", "no-cache");
        res->setHeader("Content-Type", "text/html");
        res->setHeader("Content-Length", itoa(size, size_str, 10));
        res->write((uint8_t*)render_buffer, size);
        delete [] render_buffer;
    }

}
