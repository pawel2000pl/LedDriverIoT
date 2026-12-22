
#include "favorites.h"

#include <string>
#include <Arduino.h>

#include "../lib/ArduinoJson/ArduinoJson.h"

#include "../server.h"
#include "../inputs.h"
#include "../configuration.h"
#include "../timer_shutdown.h"

namespace endpoints {

    // [{"code": "...", "color": [h, s, v, w]}, ...] - always HSVW, regardless of the web color space
    void sendFavorites(HTTPRequest* req, HTTPResponse* res) {
        JsonDocument favorites = configuration::getFavorites();
        JsonDocument response;
        JsonArray reponseArray = response.to<JsonArray>();
        unsigned size = favorites.size();
        for (unsigned i=0;i<size;i++) {
            JsonObject item = reponseArray.add<JsonObject>();
            String code = favorites[i].as<String>();
            item["code"] = code;
            const ColorChannels channels = inputs::decodeFavoriteColor(code, nullptr);
            JsonArray colorJson = item["color"].to<JsonArray>();
            colorJson.add(channels[0]);
            colorJson.add(channels[1]);
            colorJson.add(channels[2]);
            colorJson.add(channels[3]);
        }
        server::sendJson(res, response);
    }


    // The current color in the same format as an item of sendFavorites()
    void dumpFavorite(HTTPRequest* req, HTTPResponse* res) {
        std::string white = "0";
        req->getParams()->getQueryParameter("white", white);
        bool useWhite = white != "0";
        String dumped = inputs::dumpFavoriteColor(useWhite);
        ColorChannels channels = inputs::getHSVW();
        String channels_str[4] = {
            channels[0].toString<String>(10, 9),
            channels[1].toString<String>(10, 9),
            channels[2].toString<String>(10, 9),
            channels[3].toString<String>(10, 9)
        };
        char buf[128];
        int size = sprintf(buf, "{\"code\": \"%s\", \"color\": [%s, %s, %s, %s]}",
            dumped.c_str(),
            channels_str[0].c_str(),
            channels_str[1].c_str(),
            channels_str[2].c_str(),
            channels_str[3].c_str()
        );
        buf[size] = 0;
        char size_str[24];
        res->setHeader("Cache-Control", "no-cache");
        res->setHeader("Content-Type", "application/json");
        res->setHeader("Content-Length", itoa(size, size_str, 10));
        res->write((uint8_t*)buf, size);
    }


    void saveFavorites(HTTPRequest* req, HTTPResponse* res) {
        JsonDocument data;
        if (!server::readJson(req, res, data, "favorites-list", configuration::getDefaultFavorites())) return;
        configuration::setFavorites(data);
        server::sendOk(res);
    }


    void applyFavorite(HTTPRequest* req, HTTPResponse* res) {
        std::string code = "000000000";
        req->getParams()->getQueryParameter("code", code);
        inputs::source_control = inputs::scWeb;
        timer_shutdown::resetTimer();
        inputs::applyFavoriteColor(String(code.c_str()));
        server::sendOk(res);
    }


    void renderFavoriteColor(HTTPRequest* req, HTTPResponse* res) {
        const char* templateStr = (const char*)favorite_color_template_html_data;
        std::string code = "000000000";
        req->getParams()->getQueryParameter("code", code);
        inputs::applyFavoriteColor(String(code.c_str()));
        inputs::source_control = inputs::scWeb;
        timer_shutdown::resetTimer();

        const ColorChannels rgbw = inputs::getRGBW();
        char* render_buffer = new char[favorite_color_template_html_size+256];
        int size = sprintf(
            render_buffer, templateStr,
            (int)std::floor(255*rgbw[0]), (int)std::floor(255*rgbw[1]), (int)std::floor(255*rgbw[2])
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
