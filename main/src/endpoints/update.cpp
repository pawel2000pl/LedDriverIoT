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

    void update(HTTPRequest* req, HTTPResponse* res) {
        if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
            Update.printError(logs::logger);
            Update.abort();
            server::sendError(res, "Cannot begin the update", 500);
            return;
        }

        req->setBodyTimeout(UPDATE_BODY_TIMEOUT_MS);
        const size_t contentLength = req->getContentLength();
        size_t received = 0;

        const unsigned max_buf_size = 16*1024;
        std::vector<unsigned char> buf;
        buf.resize(max_buf_size+4);
        unsigned char* bufPtr = buf.data();

        while (!req->requestComplete()) {
            unsigned size = 0;
            for (int i = 0; i < 32 && max_buf_size > size; i++)
                size += req->readBytes(bufPtr+size, max_buf_size-size);
            received += size;
            if (Update.write(bufPtr, size) != size) {
                Update.printError(logs::logger);
                Update.abort();
                server::sendError(res, "Update error (network error or update file is too large)", 400);
                return;
            }
        }

        if (req->requestAborted()) {
            // requestComplete() is also true when the body was cut off: do not try to activate a truncated image
            logs::logger.printf("Update: upload incomplete, %u of %u B received\n", (unsigned)received, (unsigned)contentLength);
            Update.abort();
            server::sendError(res, "Upload incomplete (connection interrupted or timed out), the firmware was not changed", 400);
            return;
        }

        if ((!Update.end(true)) || Update.hasError())
            server::sendError(res, Update.errorString(), 500);
        else {
            modules::taskQueue.push_back([](){ESP.restart();});
            server::sendOk(res);
        }
        Update.printError(logs::logger);
    }


    void restart(HTTPRequest* req, HTTPResponse* res) {
        server::sendOk(res);
        modules::taskQueue.push_back([](){ESP.restart();});
    }

}
