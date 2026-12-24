#include "configuration.h"

#include <Arduino.h>

#include "../lib/ArduinoJson/ArduinoJson.h"

#include "../wifi.h"
#include "../server.h"
#include "../modules.h"
#include "../configuration.h"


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


    void recvConfiguration(HTTPRequest* req, HTTPResponse* res) {
        JsonDocument configuration;
        if (!server::readJson(req, res, configuration, "main", configuration::getDefaultConfiguration())) return;
        configuration::setConfiguration(configuration);
        modules::updateModules(configuration);
        server::sendOk(res);
    }


    // Downloads again only the resources whose cached version (ETag) differs from the current one, with a progress bar.
    // Each download is tried up to 3 times (timeout 30 s); HTTP 404 is the expected status of /not_found.html.
    // ?all=1 - all resources (revalidated with "no-cache", unchanged files cost only a 304).
    // Not cached files are skipped (the browser downloads them when needed), so are files without an ETag
    // (local overrides in the developer tools).
    // Scripts and styles have the version in the URL (compile_resources.py), so a new version is never in the cache yet:
    // they are not in RESOURCES, their URLs are taken from the cached (already updated) HTML files. So only the files
    // of the pages opened before in this browser are downloaded, unchanged ones are still cached under the same URL.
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
            if (resources[i]->versioned) continue;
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
            "   async function versionedFiles(page) {\n"
            "       try {\n"
            "           const response = await fetch(page, {cache: 'only-if-cached', mode: 'same-origin'});\n"
            "           if (!response.ok) return [];\n"
            "           return Array.from((await response.text()).matchAll(/(?:src|href)=\"([^\"]+[?]v=[^\"]+)\"/g), (match)=>match[1]);\n"
            "       } catch (e) {\n"
            "           return [];\n"
            "       }\n"
            "   }\n"
            "   const ATTEMPTS = 3;\n"
            "   const TIMEOUT_MS = 30000;\n"
            "   function sleep(ms) {\n"
            "       return new Promise((resolve)=>setTimeout(resolve, ms));\n"
            "   }\n"
            "   async function download(name) {\n"
            "       for (let attempt = 1; ; attempt++) {\n"
            "           const controller = new AbortController();\n"
            "           const timer = setTimeout(()=>controller.abort(), TIMEOUT_MS);\n"
            "           try {\n"
            "               const response = await fetch(name, {cache: 'no-cache', signal: controller.signal});\n"
            "               await response.arrayBuffer();\n"
            "               if (response.ok || (response.status === 404 && name === '/not_found.html')) return;\n"
            "               throw new Error('HTTP ' + response.status);\n"
            "           } catch (e) {\n"
            "               if (attempt >= ATTEMPTS) throw e;\n"
            "               document.getElementById('upgrade_status').textContent = 'Please wait, upgrading the client app... (retrying ' + name + ')';\n"
            "               await sleep(1000 * attempt);\n"
            "           } finally {\n"
            "               clearTimeout(timer);\n"
            "           }\n"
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
            "       const downloadList = async (names, progressStart)=>{\n"
            "           for (let i = 0; i < names.length; i++) {\n"
            "               await download(names[i]);\n"
            "               progress.value = progressStart + 50 * (i + 1) / names.length;\n"
            "           }\n"
            "       };\n"
            "       await downloadList(outdated, 0);\n"
            "       const files = new Set();\n"
            "       for (const [name] of RESOURCES) {\n"
            "           if (!name.endsWith('.html')) continue;\n"
            "           for (const file of await versionedFiles(name))\n"
            "               if (all || await cachedEtag(file) === undefined) files.add(file);\n"
            "       }\n"
            "       await downloadList(Array.from(files), 50);\n"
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
