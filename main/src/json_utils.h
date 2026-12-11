#pragma once
// IWYU pragma: always_keep
// The ArduinoJson Converter for fixedpoint below is used implicitly (JsonArray::add(fixed32_c), .as<fixed32_c>()),
// which include-cleaner does not see. It must be visible wherever fixed point numbers go to or from JSON:
// fixedpoint converts implicitly to integers/bool, so without it the code may compile with a different conversion.

#include <type_traits>

#include "lib/ArduinoJson/ArduinoJson.h"
#include "common_types.h"

namespace ArduinoJson {
    template<typename T, typename TC, unsigned frac_bits>
    struct Converter<fixedpoint<T, TC, frac_bits>> {

        using FP = fixedpoint<T, TC, frac_bits>;

        static void toJson(const FP& src, JsonVariant dst) {
            dst.set((float)src);
        }

        static FP fromJson(JsonVariantConst src) {
            return FP::from_float(src.as<float>());
        }

        static bool checkJson(JsonVariantConst src) {
            return src.is<float>() || src.is<int>();
        }
    };
}


// A number from JSON clamped to [lo, hi]. Also for validated JSON: the validator compares the value rounded to float,
// so a number slightly out of the range can pass, and some requests are not validated at all (POST /color.json).
// NaN gives lo; a missing value or a value that is not a number reads as 0 (then clamped).
template<typename T>
T jsonConstrained(const JsonVariantConst value, const T lo, const T hi) {
    static_assert(std::is_arithmetic<T>::value, "jsonConstrained: use jsonFixed32() for fixed point numbers");
    const double x = value.as<double>();
    if (!(x > (double)lo)) return lo;
    if (x >= (double)hi) return hi;
    return (T)x;
}


// As jsonConstrained(), for fixed32_c - the float is clamped before the conversion, so it cannot overflow
inline fixed32_c jsonFixed32(const JsonVariantConst value, const float lo, const float hi) {
    return fixed32_c::from_float(jsonConstrained<float>(value, lo, hi));
}
