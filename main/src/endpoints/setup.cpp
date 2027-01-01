#include "setup.h"

#include <array>
#include <string>
#include <Arduino.h>

#include "../lib/ArduinoJson/ArduinoJson.h"

#include "../knobs.h"
#include "../server.h"
#include "../outputs.h"
#include "../setup_wizard.h"

namespace endpoints {

    // The same format as "setup-token" in config.schema.json
    bool isValidToken(const std::string& token) {
        if (token.size() < 16 || token.size() > 64) return false;
        for (char c : token)
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
                return false;
        return true;
    }


    void sendBusy(HTTPResponse* res) {
        server::sendError(res, "The setup wizard is running on another device", 409);
    }


    // POST {"token": "...", "duty": [4 x 0..2047], "invert": bool, "frequency": 1000..32000}
    // Turns on the direct mode and sets the outputs (physical outputs, raw LEDC duty)
    void setupOutput(HTTPRequest* req, HTTPResponse* res) {
        JsonDocument data;
        if (!server::readJson(req, res, data, "setup-output")) return;
        if (!setup_wizard::acquire(data["token"].as<String>())) {
            sendBusy(res);
            return;
        }
        std::array<unsigned, 4> duty;
        for (int i = 0; i < 4; i++)
            duty[i] = data["duty"][i].as<unsigned>();
        outputs::setDirectMode(true);
        outputs::writeDirect(duty, data["invert"].as<bool>(), data["frequency"].as<unsigned>());
        server::sendOk(res);
    }


    void addArray(JsonDocument& document, const char* key, const std::array<float, 4>& values) {
        JsonArray array = document[key].to<JsonArray>();
        for (float value : values)
            array.add(value);
    }


    // GET ?token=...[&reset=1]
    // Raw potentiometer statistics since the previous reset (also refreshes the wizard watchdog)
    void setupKnobs(HTTPRequest* req, HTTPResponse* res) {
        std::string token;
        std::string reset = "0";
        req->getParams()->getQueryParameter("token", token);
        req->getParams()->getQueryParameter("reset", reset);
        if (!isValidToken(token)) {
            server::sendError(res, "Invalid token", 400);
            return;
        }
        if (!setup_wizard::acquire(String(token.c_str()))) {
            sendBusy(res);
            return;
        }
        const knobs::RawStatistics statistics = knobs::getRawStatistics(reset != "0");
        JsonDocument response;
        response["status"] = "ok";
        JsonArray enabled = response["enabled"].to<JsonArray>();
        for (bool value : statistics.enabled)
            enabled.add(value);
        addArray(response, "last", statistics.last);
        addArray(response, "min", statistics.min);
        addArray(response, "max", statistics.max);
        addArray(response, "mean", statistics.mean);
        addArray(response, "deviation", statistics.deviation);
        response["samples"] = statistics.samples;
        server::sendJson(res, response);
    }

}
