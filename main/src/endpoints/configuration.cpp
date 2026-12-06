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


    // Downloads again only the resources whose cached version (ETag) differs from the current one, with a progress bar.
    // ?all=1 - all resources (revalidated with "no-cache", unchanged files cost only a 304).
    // Not cached files are skipped (the browser downloads them when needed), so are files without an ETag
    // (local overrides in the developer tools).
    void invalidateCache(HTTPRequest* req, HTTPResponse* res) {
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
            "<p id=\"upgrade_status\">Please wait, upgrading the client app...</p>\n"
            "<progress id=\"upgrade_progress\" value=\"0\" max=\"100\"></progress>\n"
            "<script>\n"
            "   const RESOURCES = [\n"
        );
        for (unsigned i=0;i<resources_count;i++) {
            res->print("       ['");
            res->print(resources[i]->name);
            res->print("', '");
            res->print(resources[i]->etag);
            res->print("'],\n");
        }
        res->print(
            "   ];\n"
            "   async function cachedEtag(name) {\n"
            "       try {\n"
            "           const response = await fetch(name, {cache: 'only-if-cached', mode: 'same-origin'});\n"
            "           if (response.body) response.body.cancel().catch(()=>{});\n"
            "           return response.ok ? response.headers.get('ETag') : undefined;\n"
            "       } catch (e) {\n"
            "           return undefined;\n"
            "       }\n"
            "   }\n"
            "   async function upgrade() {\n"
            "       const all = new URLSearchParams(location.search).has('all');\n"
            "       const progress = document.getElementById('upgrade_progress');\n"
            "       const outdated = [];\n"
            "       for (const [name, etag] of RESOURCES) {\n"
            "           const cached = all ? '' : await cachedEtag(name);\n"
            "           if (typeof cached === 'string' && cached !== etag) outdated.push(name);\n"
            "       }\n"
            "       progress.max = Math.max(outdated.length, 1);\n"
            "       for (let i = 0; i < outdated.length; i++) {\n"
            "           await (await fetch(outdated[i], {cache: 'no-cache'})).arrayBuffer();\n"
            "           progress.value = i + 1;\n"
            "       }\n"
            "       progress.value = progress.max;\n"
            "       const back = document.referrer;\n"
            "       if (back.startsWith(location.origin + '/') && !back.includes('/invalidate_cache'))\n"
            "           location.replace(back);\n"
            "       else\n"
            "           location.replace('/');\n"
            "   }\n"
            "   upgrade().catch(()=>{\n"
            "       document.getElementById('upgrade_status').textContent = 'Upgrading the client app failed. Refresh this page to try again.';\n"
            "   });\n"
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
