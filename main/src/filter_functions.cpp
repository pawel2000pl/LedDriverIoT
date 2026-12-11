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
	invabsfdiff = 1 / std::abs(fmax-fmin);
}


MixedFunction::MixedFunction(ArithmeticFloatFunction fun) {
	approximation.fit<float>(fun, 0, 1);
	fmin = approximation(0);
	fmax = approximation(1);
	minff = std::min(fmin, fmax);
	invabsfdiff = 1 / std::abs(fmax-fmin);
}


fixed64_f MixedFunction::operator()(fixed64_f x) const {
	return constrain<fixed64_f>((approximation(constrain<fixed64_f>(x, 0, 1)) - minff) * invabsfdiff, 0, 1);
}


ArithmeticFloatFunction normalizeFunction(ArithmeticFloatFunction fun, fixed64_f min_x=0, fixed64_f max_x=1) {
	const fixed64_f fmin = fun(min_x);
	const fixed64_f fmax = fun(max_x);
	const fixed64_f x_diff = max_x-min_x;
	const fixed64_f minff = std::min(fmin, fmax);
	const fixed64_f absfdiff = std::abs(fmax-fmin);
	return [=](fixed64_f x) { return (fun(x*x_diff+min_x)-minff) / absfdiff; };
}


ArithmeticFloatFunction symFunction(ArithmeticFloatFunction fun) {
	return [=](float x) { return 1.f-fun(1.f-x); };
}


constexpr const unsigned filterFunctionsCount = 9;
const std::array<ArithmeticFloatFunction, filterFunctionsCount> filterFunctions = {
	[](float x) {return x; },
	[](float x) {return x*x; },
	[](float x) {return std::sqrt(x); },
	normalizeFunction([](float x) { return std::exp(M_PI*(x-1)); }),
	normalizeFunction([](float x) { return std::asin(x*2-1); }),
	normalizeFunction([](float x) { return std::cos((x - 1) * M_PI); }),
	symFunction([](float x) {return x*x; }),
	symFunction([](float x) {return std::sqrt(x); }),
	normalizeFunction(symFunction([](float x) { return std::exp(M_PI*(x-1)); }))
};


MixedFunction mixFilterFunctions(const std::vector<float>& filters) {
	return MixedFunction((ArithmeticFloatFunction)([&](float x) {
		fixed64_f sum = 0;
		unsigned loopEnd = std::min(filterFunctionsCount, filters.size());
		for (int i=0;i<loopEnd;i++)
			if (filters[i] != 0)
				sum += filters[i] * filterFunctions[i](x);
		return sum;
	}));
}
