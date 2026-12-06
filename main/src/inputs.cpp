#include <cmath>
#include "inputs.h"
#include "outputs.h"
#include "conversions.h"

namespace inputs {

    SourceControl source_control = scKnobs;

    ColorChannels prepareRGBW(fixed32_c r, fixed32_c g, fixed32_c b, fixed32_c w) {
        fixed32_c h, s, v;
        rgbToHsv(r, g, b, h, s, v);
        ColorChannels raw = outputs::getColor();
        raw[3] = w;
        raw[2] = v;
        if (v != 0) {
            raw[1] = s;
            if (s != 0)
                raw[0] = h;
        }
        return raw;
    }


    void setRGBW(fixed32_c r, fixed32_c g, fixed32_c b, fixed32_c w) {
        outputs::setColor(prepareRGBW(r, g, b, w));
    }


    ColorChannels prepareHSVW(fixed32_c h, fixed32_c s, fixed32_c v, fixed32_c w) {
        return {h, s, v, w};
    }


    void setHSVW(fixed32_c h, fixed32_c s, fixed32_c v, fixed32_c w) {
        outputs::setColor(prepareHSVW(h, s, v, w));
    }


    ColorChannels prepareHSLW(fixed32_c h, fixed32_c s, fixed32_c l, fixed32_c w) {
        fixed32_c hr, sr, vr;
        hslToHsv(h, s, l, hr, sr, vr);
        ColorChannels raw = outputs::getColor();
        raw[3] = w;
        raw[2] = vr;
        raw[0] = hr;
        if (l != 1 && l != 0)
            raw[1] = sr;
        return raw;
    }


    void setHSLW(fixed32_c h, fixed32_c s, fixed32_c l, fixed32_c w) {
        outputs::setColor(prepareHSLW(h, s, l, w));
    }


    ColorChannels prepareAuto(const String& colorspace, const ColorChannels& color) {
        if (colorspace == "rgb") return prepareRGBW(color[0], color[1], color[2], color[3]);
        if (colorspace == "hsv") return prepareHSVW(color[0], color[1], color[2], color[3]);
        if (colorspace == "hsl") return prepareHSLW(color[0], color[1], color[2], color[3]);
        return color;
    }


    void setAuto(const String& colorspace, const ColorChannels& color) {
        if (colorspace == "rgb") return setRGBW(color[0], color[1], color[2], color[3]);
        if (colorspace == "hsv") return setHSVW(color[0], color[1], color[2], color[3]);
        if (colorspace == "hsl") return setHSLW(color[0], color[1], color[2], color[3]);
        if (colorspace == "raw") return outputs::setColor(color);
    }


    ColorChannels getRGBW() {
        ColorChannels raw = outputs::getColor();
        fixed32_c r, g, b;
        hsvToRgb(raw[0], raw[1], raw[2], r, g, b);
        return {r, g, b, raw[3]};
    }


    ColorChannels getHSVW() {
        return outputs::getColor();
    }


    ColorChannels getHSLW() {
        ColorChannels raw = outputs::getColor();
        fixed32_c h, s, l;
        hsvToHsl(raw[0], raw[1], raw[2], h, s, l);
        return {h, s, l, raw[3]};
    }


    ColorChannels getAuto(const String& colorspace) {
        if (colorspace == "rgb") return getRGBW();
        if (colorspace == "hsv") return getHSVW();
        if (colorspace == "hsl") return getHSLW();
        if (colorspace == "raw") return outputs::getColor();
        return {0, 0, 0, 0};
    }


    void byteToHex(unsigned char value, char* ptr) {
        unsigned char lo = value & 0xF;
        unsigned char hi = value >> 4;
        ptr[0] = (hi <= 9) ? ('0' + hi) : (('A' - 10) + hi);
        ptr[1] = (lo <= 9) ? ('0' + lo) : (('A' - 10) + lo);
    }


    String dumpFavoriteColor(const bool useWhite) {
        ColorChannels raw = outputs::getColor();
        char buf[16];
        buf[0] = useWhite ? '1' : '0';
        byteToHex((int)std::round(255*raw[0]), buf+1);
        byteToHex((int)std::round(255*raw[1]), buf+3);
        byteToHex((int)std::round(255*raw[2]), buf+5);
        byteToHex((int)std::round(255*raw[3]), buf+7);
        buf[9] = 0;
        return String(buf);
    }


    unsigned charToDigit(char chr) {
        if (chr <= '9') return chr - '0';
        if (chr >= 'a') return chr - 'a' + 10;
        return chr - 'A' + 10;
    }


    ColorChannels decodeFavoriteColor(const String& formattedColor, bool* useWhitePtr) {
        const char* buf = formattedColor.c_str();
        unsigned useWhite = charToDigit(buf[0]);
        unsigned h = (charToDigit(buf[1]) << 4) | charToDigit(buf[2]);
        unsigned s = (charToDigit(buf[3]) << 4) | charToDigit(buf[4]);
        unsigned v = (charToDigit(buf[5]) << 4) | charToDigit(buf[6]);
        unsigned w = (charToDigit(buf[7]) << 4) | charToDigit(buf[8]);
        if (useWhitePtr) *useWhitePtr = useWhite;
        return {(fixed32_c)h / 255, (fixed32_c)s / 255, (fixed32_c)v / 255,  (fixed32_c)w / 255};
    }


    ColorChannels favoriteColorPreview(const String& colorspace, const String& formattedColor) {
        ColorChannels color = decodeFavoriteColor(formattedColor, NULL);
        ColorChannels original = outputs::getColor();
        outputs::setColor(color);
        ColorChannels preview = getAuto(colorspace);
        outputs::setColor(original);
        return preview;
    }


    void applyFavoriteColor(const String& formattedColor) {
        bool useWhite = false;
        ColorChannels color = decodeFavoriteColor(formattedColor, &useWhite);
        if (!useWhite) {
            ColorChannels raw = outputs::getColor();
            color[3] = raw[3];
        }
        outputs::setColor(color);
    }

}
