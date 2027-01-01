#include "outputs.h"

#include "../outputs.h"

namespace endpoints {

    void getTailoredScaling(HTTPRequest* req, HTTPResponse* res) {
        ColorChannels scaling = outputs::getTailoredScaling();
        char buf[64];
        int size = 0;
        buf[size++] = '[';
        size += scaling[0].toCharBuf(buf + size, 10, 12);
        buf[size++] = ',';
        size += scaling[1].toCharBuf(buf + size, 10, 12);
        buf[size++] = ',';
        size += scaling[2].toCharBuf(buf + size, 10, 12);
        buf[size++] = ',';
        size += scaling[3].toCharBuf(buf + size, 10, 12);
        buf[size++] = ']';
        buf[size] = 0;
        char size_str[24];
        res->setHeader("Cache-Control", "no-cache");
        res->setHeader("Content-Type", "application/json");
        res->setHeader("Content-Length", itoa(size, size_str, 10));
        res->write((uint8_t*)buf, size);
    }

}
