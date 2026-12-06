#include "animations.h"

#include "../server.h"
#include "../animations.h"
#include "../configuration.h"
#include "../timer_shutdown.h"
#include "../dynamic_buffers.h"

namespace endpoints {


    void stopAnimation(HTTPRequest* req, HTTPResponse* res) {
        animations::stopAnimation();
        server::sendOk(res);
    }


    void sendAnimations(HTTPRequest* req, HTTPResponse* res) {
        auto stream = configuration::getAnimationsStream();
        char size_str[24];
        int size = stream->available();
        res->setHeader("Cache-Control", "no-cache");
        res->setHeader("Content-Type", "application/json");
        res->setHeader("Content-Length", itoa(size, size_str, 10));
        res->setStatusCode(200);
        uint8_t buf[256];
        while (stream->available()) {
            unsigned bytesRead = stream->readBytes(buf, 256);
            res->write(buf, bytesRead);
        }
    }


    void saveAnimations(HTTPRequest* req, HTTPResponse* res) {
        JsonDocument data;
        if (!server::readJson(req, res, data, "animations-list", configuration::getDefaultAnimations())) return;
        configuration::setAnimations(data);
        server::sendOk(res);
    }


    void startAnimation(HTTPRequest* req, HTTPResponse* res) {
        JsonDocument data;
        timer_shutdown::resetTimer();
        if (!server::readJson(req, res, data, "animation-start")) return;
        server::sendOk(res);
        animations::startAnimation(data["id"].as<unsigned>());
    }


    void testAnimation(HTTPRequest* req, HTTPResponse* res) {
        JsonDocument data;
        timer_shutdown::resetTimer();
        if (!server::readJson(req, res, data, "animation-sequence")) return;
        server::sendOk(res);
        animations::startAnimationFromJson(data);
    }


    void defaultAnimation(HTTPRequest* req, HTTPResponse* res) {
        animations::startBuiltinAnimation(animations::default_scaling);
        server::sendOk(res);
    }


    static void sendAnimationScaling(HTTPResponse* res) {
        JsonDocument data;
        animations::scalingToJson(animations::getScaling(), data.to<JsonObject>());
        server::sendJson(res, data, 256);
    }


    void getAnimationScaling(HTTPRequest* req, HTTPResponse* res) {
        sendAnimationScaling(res);
    }


    void setAnimationScaling(HTTPRequest* req, HTTPResponse* res) {
        // missing keys keep their current values
        JsonDocument current;
        animations::scalingToJson(animations::getScaling(), current.to<JsonObject>());
        JsonDocument data;
        if (!server::readJson(req, res, data, "animation-scaling", current)) return;
        animations::setScaling(animations::scalingFromJson(data));
        sendAnimationScaling(res);
    }


}
