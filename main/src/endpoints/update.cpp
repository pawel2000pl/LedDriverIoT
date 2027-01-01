#include "update.h"

#include <Update.h>
#include <Arduino.h>

#include "configuration.h"

#include "../logs.h"
#include "../server.h"
#include "../modules.h"

namespace endpoints {

    // Over a weak Wi-Fi link the upload can stall for a few seconds (TCP retransmissions);
    // the default body timeout of the server (2 s) cut such uploads off
    static const unsigned long UPDATE_BODY_TIMEOUT_MS = 15000;

    // After an error a remaining body up to this size is still read: closing the connection with unread data
    // resets it and the client could lose the error message
    static const size_t UPDATE_DISCARD_LIMIT = 64 * 1024;

    // An update sent in parts (POST /update?offset=&total=): the next expected offset and the size of the whole file,
    // both 0 when there is none, equal after a finished update (until the restart)
    static size_t partsReceived = 0;
    static size_t partsTotal = 0;


    static void discardBody(HTTPRequest* req) {
        unsigned char buf[128];
        if (req->getContentLength() <= UPDATE_DISCARD_LIMIT)
            while (!req->requestComplete())
                req->readBytes(buf, sizeof(buf));
    }


    static void sendUpdateError(HTTPRequest* req, HTTPResponse* res, const String& message, int code) {
        discardBody(req);
        server::sendError(res, message, code);
    }


    static bool beginUpdate(HTTPRequest* req, HTTPResponse* res) {
        partsReceived = partsTotal = 0;
        // an update in parts that has never been finished
        if (Update.isRunning())
            Update.abort();
        if (Update.begin(UPDATE_SIZE_UNKNOWN))
            return true;
        Update.printError(logs::logger);
        Update.abort();
        sendUpdateError(req, res, "Cannot begin the update", 500);
        return false;
    }


    // Writes the whole request body to the flash; after an error the update is aborted and the response is sent
    static bool writeBody(HTTPRequest* req, HTTPResponse* res) {
        req->setBodyTimeout(UPDATE_BODY_TIMEOUT_MS);
        const size_t contentLength = req->getContentLength();
        size_t received = 0;

        const unsigned max_buf_size = 16 * 1024;
        std::vector<unsigned char> buf;
        buf.resize(max_buf_size + 4);
        unsigned char* bufPtr = buf.data();

        while (!req->requestComplete()) {
            unsigned size = 0;
            for (int i = 0; i < 32 && max_buf_size > size; i++)
                size += req->readBytes(bufPtr + size, max_buf_size - size);
            received += size;
            if (Update.write(bufPtr, size) != size) {
                const String error = Update.errorString();
                Update.printError(logs::logger);
                Update.abort();
                sendUpdateError(req, res, error, 400);
                return false;
            }
        }

        if (req->requestAborted()) {
            // requestComplete() is also true when the body was cut off: do not try to activate a truncated image
            logs::logger.printf("Update: upload incomplete, %u of %u B received\n", (unsigned)received, (unsigned)contentLength);
            Update.abort();
            server::sendError(res, "Upload incomplete (connection interrupted or timed out), the firmware was not changed", 400);
            return false;
        }
        return true;
    }


    static bool finishUpdate(HTTPResponse* res) {
        const bool success = Update.end(true) && !Update.hasError();
        if (success) {
            modules::taskQueue.push_back([]() { ESP.restart(); });
            server::sendOk(res);
        } else
            server::sendError(res, Update.errorString(), 500);
        Update.printError(logs::logger);
        return success;
    }


    static bool getSizeParameter(HTTPRequest* req, const char* name, size_t& value) {
        std::string text;
        if (!req->getParams()->getQueryParameter(name, text) || text.empty() || text.size() > 9)
            return false;
        value = 0;
        for (const char c : text) {
            if (c < '0' || c > '9') return false;
            value = 10 * value + (c - '0');
        }
        return true;
    }


    // The parts have to come in order, offset 0 starts a new update (also when another one has not been finished),
    // the part that ends at `total` activates the firmware. A response means that the part has been written - the web panel
    // shows the real progress this way (a browser knows only how much it has put into its own buffers).
    // A browser repeats a request on its own when a keep-alive connection breaks before the response, so the last written part
    // sent again is only confirmed. Parts of two different files cannot be activated: the image contains its checksum.
    static void updatePart(HTTPRequest* req, HTTPResponse* res) {
        const size_t length = req->getContentLength();
        size_t offset = 0;
        size_t total = 0;
        if (!getSizeParameter(req, "offset", offset) || !getSizeParameter(req, "total", total)
            || length == 0 || offset >= total || length > total - offset) {
            sendUpdateError(req, res, "Invalid part of the update", 400);
            return;
        }

        if (offset == 0) {
            if (!beginUpdate(req, res)) return;
            partsTotal = total;
        } else if (total == partsTotal && offset + length == partsReceived) {
            discardBody(req);
            server::sendOk(res);
            return;
        } else if (total != partsTotal || offset != partsReceived) {
            sendUpdateError(req, res, "Unexpected part of the update (the device was restarted or another update has been started)", 409);
            return;
        }

        if (!writeBody(req, res)) {
            partsReceived = partsTotal = 0;
            return;
        }
        partsReceived += length;

        if (partsReceived < partsTotal)
            server::sendOk(res);
        else if (!finishUpdate(res))
            partsReceived = partsTotal = 0;
    }


    // POST /update - the whole file in one request (e.g. curl --data-binary),
    // POST /update?offset=&total= - a part of it (the web panel)
    void update(HTTPRequest* req, HTTPResponse* res) {
        if (req->getParams()->getQueryParameterCount() > 0) {
            updatePart(req, res);
            return;
        }
        if (beginUpdate(req, res) && writeBody(req, res))
            finishUpdate(res);
    }


    void restart(HTTPRequest* req, HTTPResponse* res) {
        server::sendOk(res);
        modules::taskQueue.push_back([]() { ESP.restart(); });
    }

}
