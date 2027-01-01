#include <array>
#include <cmath>
#include <algorithm>
#include "constrain.h"
#include "filter_functions.h"
#include "lib/fixedpoint/polyapprox.h"


MixedFunction::MixedFunction(ArithmeticFunction fun) {
    approximation.fit<fixed64_f>(fun, 0, 1);
    fmin = approximation(0);
    fmax = approximation(1);
    minff = std::min(fmin, fmax);
    invabsfdiff = 1 / std::abs(fmax - fmin);
}


MixedFunction::MixedFunction(ArithmeticFloatFunction fun) {
    approximation.fit<float>(fun, 0, 1);
    fmin = approximation(0);
    fmax = approximation(1);
    minff = std::min(fmin, fmax);
    invabsfdiff = 1 / std::abs(fmax - fmin);
}


fixed64_f MixedFunction::operator()(fixed64_f x) const {
    return constrain<fixed64_f>((approximation(constrain<fixed64_f>(x, 0, 1)) - minff) * invabsfdiff, 0, 1);
}


ArithmeticFloatFunction normalizeFunction(ArithmeticFloatFunction fun, float min_x = 0, float max_x = 1) {
    const float fmin = fun(min_x);
    const float fmax = fun(max_x);
    const float x_diff = max_x - min_x;
    const float minff = std::min(fmin, fmax);
    const float absfdiff = std::abs(fmax - fmin);
    return [=](float x) { return (fun(x * x_diff + min_x) - minff) / absfdiff; };
}


ArithmeticFloatFunction symFunction(ArithmeticFloatFunction fun) {
    return [=](float x) { return 1.f - fun(1.f - x); };
}


const std::array filterFunctions{
    ArithmeticFloatFunction{[](float x) { return x; }},
    ArithmeticFloatFunction{[](float x) { return x * x; }},
    ArithmeticFloatFunction{[](float x) { return std::sqrt(x); }},
    normalizeFunction([](float x) { return std::exp(M_PI * (x - 1)); }),
    normalizeFunction([](float x) { return std::asin(x * 2 - 1); }),
    normalizeFunction([](float x) { return std::cos((x - 1) * M_PI); }),
    symFunction([](float x) { return x * x; }),
    symFunction([](float x) { return std::sqrt(x); }),
    normalizeFunction(symFunction([](float x) { return std::exp(M_PI * (x - 1)); }))};


MixedFunction mixFilterFunctions(const std::vector<float>& filters) {
    return MixedFunction(ArithmeticFloatFunction{[&](float x) {
        float sum = 0;
        unsigned loopEnd = std::min(filterFunctions.size(), filters.size());
        for (int i = 0; i < loopEnd; i++)
            if (filters[i] != 0)
                sum += filters[i] * filterFunctions[i](x);
        return sum;
    }});
}
