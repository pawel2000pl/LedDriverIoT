#include "configuration.h"

#include <Arduino.h>

#include "../lib/ArduinoJson/ArduinoJson.h"

#include "../wifi.h"
#include "../server.h"
#include "../modules.h"
#include "../configuration.h"
#include "../validate_json.h"


namespace endpoints {

    void sendConfiguration(HTTPRequest* req, HTTPResponse* res) {
        auto stream = configuration::getConfigStream();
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


    void customValidator(HTTPRequest* req, HTTPResponse* res) {
        JsonDocument testJson;
        if (!server::readJson(req, res, testJson)) return;
        const auto configSchema = configuration::getConfigSchema();
        const String schemaName = testJson["type"].as<String>();
        auto data = testJson["data"];
        const String assertMessage = validateJson(data, configSchema, configSchema[schemaName], ".", testJson["default"]);
        if (assertMessage != "") {
            server::sendError(res, assertMessage, 422);
            return;
        }
        JsonDocument resultData;
        resultData["status"] = "ok";
        resultData["data"] = data;
        server::sendJson(res, resultData);
    }


    void recvConfiguration(HTTPRequest* req, HTTPResponse* res) {
        JsonDocument configuration;
        if (!server::readJson(req, res, configuration, "main", configuration::getDefaultConfiguration())) return;
        configuration::setConfiguration(configuration);
        modules::updateModules(configuration);
        server::sendOk(res);
    }


    void invalidateCache(HTTPRequest* req, HTTPResponse* res) {
        res->setHeader("Clear-Site-Data", "\"*\"");
        res->setHeader("Content-Type", "text/html");
        res->setHeader("Cache-Control", "no-cache");
        res->print(
            "<style>\n"
            "html, body {\n"
            "    max-width: 100wv;\n"
            "    font-family: Arial;\n"
            "    text-align: center;\n"
            "    @media (prefers-color-scheme: dark) {\n"
            "        color: white;\n"
            "        background: black;\n"
            "    }\n"
            "}\n"
            "</style>\n"
            "<p>Please wait, upgrading the client app...</p>\n"
            "<progress id=\"upgrade_progress\" value=\"0\" max=\"100\"/>\n"
            "<script defer>\n"
            "   async function upgrade() {\n"
        );
        for (unsigned i=0;i<resources_count;i++) {
            res->print("       await (await fetch('");
            res->print(resources[i]->name);
            res->print("', {cache: 'reload'})).text();\n");
            res->print("       document.getElementById('upgrade_progress').value = ");
            res->print((int)((i+1) * 100 / resources_count));
            res->print(";\n");
        }
        res->print(
            "       localStorage.removeItem('version');\n"
            "       history.go(-1);\n"
            "   }\n"
            "   upgrade();"
            "</script>\n"
        );
    }


    void getVersionInfo(HTTPRequest* req, HTTPResponse* res) {
        server::sendJson(res, configuration::getVersionInfo());
    }


    void deleteCert(HTTPRequest* req, HTTPResponse* res) {
        server::sendOk(res);
        configuration::deleteCert();
    }


    void sendNetworks(HTTPRequest* req, HTTPResponse* res) {
        unsigned lengthSum = 0;
        const auto& scannedNetworks = wifi::getScannedNetworks();
        if (scannedNetworks.size()) {
            for (auto s : scannedNetworks) lengthSum += s.length();
            unsigned bufSize = lengthSum + 64 * scannedNetworks.size() + 32;
            JsonDocument networkList;
            for (auto s : scannedNetworks) networkList.add(s);
            server::sendJson(res, networkList, bufSize);
        } else{
            res->setHeader("Cache-Control", "no-cache");
            res->setHeader("Content-Type", "application/json");
            res->setHeader("Content-Length", "2");
            res->setStatusCode(200);
            res->print("[]");
        }
    }

}
