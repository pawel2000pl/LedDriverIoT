#include "network.h"

#include <Arduino.h>

#include "../lib/ArduinoJson/ArduinoJson.h"

#include "../wifi.h"
#include "../server.h"
#include "../modules.h"
#include "../server.h"

namespace endpoints {

    void connectToNetworkEndpoint(HTTPRequest* req, HTTPResponse* res) {
        JsonDocument data;
        if (!server::readJson(req, res, data, "wifi-entry")) return;
        server::sendOk(res);
        const String ssid = data["ssid"].as<String>();
        const String password = data["password"].as<String>();
        const bool hidden = data["hidden"].as<bool>();
        const bool periodic_scan = data["periodic_scan"].as<bool>();
        modules::taskQueue.push_back([=]() { wifi::connectToNetwork(wifi::WiFiConfigEntry(ssid, password, hidden, periodic_scan)); });
    }


    void autoScanWifiEndpoint(HTTPRequest* req, HTTPResponse* res) {
        server::sendOk(res);
        modules::taskQueue.push_back(wifi::scanNetworks);
    }


    void openAccessPointEndpoint(HTTPRequest* req, HTTPResponse* res) {
        server::sendOk(res);
        modules::taskQueue.push_back(wifi::openAccessPoint);
    }


    void reconnect(HTTPRequest* req, HTTPResponse* res) {
        server::sendOk(res);
        modules::taskQueue.push_back([]() {
            wifi::disconnect();
            wifi::autoConnectWifi();
        });
    }

}
