#include "knobs.h"
#include <functional>
#include <array>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <algorithm>
#include "hardware_configuration.h"
#include "inputs.h"
#include "constrain.h"
#include "hardware_configuration.h"
#include "common_types.h"
#include "timer_shutdown.h"
#include "json_utils.h"

namespace knobs {

    ColorChannels lastKnobValues = {0,0,0,0};
    String knobColorspace = "hsv";
    std::function<fixed32_c(fixed32_c)> applyBias = [](fixed32_c x){return x;};
    std::array<unsigned, 4> potentiometerMapping = {0, 0, 0, 0};
    std::array<bool, 4> invertKnobs = {false, false, false, false};

    fixed32_c epsilon = 0;
    fixed32_c reduction = 0.1;
    ColorChannels knobsAmortisation = {0,0,0,0};

    const fixed32_c analogResolution = 1.44f / ANALOG_READ_MAX;
    const char* colorspaces[] = {"hsv", "hsl", "rgb"};
    const char* channels[][4] = {{"hue", "saturation", "value", "white"}, {"hue", "saturation", "lightness", "white"}, {"red", "green", "blue", "white"}};



    void updateConfiguration(const JsonVariantConst configuration) {
        const auto bias = configuration["hardware"]["bias"];
        const auto channelsJson = configuration["channels"];
        const fixed32_c biasUp = jsonFixed32(bias["up"], 0, 1);
        const fixed32_c biasDown = jsonFixed32(bias["down"], 0, 1);
        // up + down close to 1 (both can be up to 1) would divide by zero
        const fixed32_c biasRange = std::max<fixed32_c>(1 - biasUp - biasDown, fixed32_c::fraction(1, 100));
        epsilon = jsonFixed32(configuration["hardware"]["knobActivateDelta"], 0, 1);
        reduction = exp(-jsonConstrained<float>(configuration["hardware"]["knobsNoisesReduction"], 0, 1000));
        applyBias = [=](fixed32_c x) { return constrain<fixed32_c>((x - biasDown) / biasRange, 0, 1); };
        knobColorspace = channelsJson["knobMode"].as<String>();
        const char** channelsInCurrentColorspace = channels[0];
        for (int i=0;i<3;i++)
            if (knobColorspace == colorspaces[i])
                channelsInCurrentColorspace = channels[i];
        const auto potentiometerConfiguration = configuration["hardware"]["potentiometerConfiguration"];
        // 0..3 - potentiometer, 4 - constant 0 (also for invalid values), 5 - constant 1
        for (int i=0;i<4;i++) {
            const int selected = potentiometerConfiguration[channelsInCurrentColorspace[i]].as<int>();
            potentiometerMapping[i] = selected >= 0 && selected <= 5 ? selected : 4;
        }
        const auto invertKnobsJson = configuration["hardware"]["invertKnobs"];
        for (int i=0;i<4;i++)
            invertKnobs[i] = invertKnobsJson[i].as<bool>();
    }


    // The bias comes first (it compensates the potentiometer voltage range), the inversion is applied to the result
    fixed32_c knobValue(unsigned index, fixed32_c reading) {
        const fixed32_c value = applyBias(reading);
        return invertKnobs[index] ? 1 - value : value;
    }


    void setFromKnobs(const ColorChannels& values) {
        const fixed32_c fixedValues[6] = {knobValue(0, values[0]), knobValue(1, values[1]), knobValue(2, values[2]), knobValue(3, values[3]), 0, 1};
        ColorChannels outputChannels;
        for (int i=0;i<4;i++)
            outputChannels[i] = potentiometerMapping[i] < 6 ? fixedValues[potentiometerMapping[i]] : (fixed32_c)0;
        inputs::setAuto(knobColorspace, outputChannels);
    }


    template<typename T, typename U=T>
    T maxAbsDifference(const std::array<T, 4>& a, const std::array<U, 4>& b) {
        T result = 0;
        for (int i=0;i<4;i++) {
            T test = std::abs(a[i] - b[i]);
            if (test > result)
                result = test;
        }
        return result;
    }


    template<typename T>
    T sqr(T x) {
        return x * x;
    }


    void checkIfKnobsMoved(const ColorChannels& values, bool force) {
        fixed32_c md = maxAbsDifference<fixed32_c>(values, lastKnobValues);
        bool largeChange = md > epsilon;
        if (largeChange || force)
            timer_shutdown::resetTimer();
        if (largeChange || (inputs::source_control == inputs::scKnobs && md > analogResolution) || force) {
            inputs::source_control = inputs::scKnobs;
            for (int i=0;i<4;i++)
                lastKnobValues[i] = values[i];
            setFromKnobs(values);
        }
    }


    namespace statistics {

        // The readings are accumulated as integers in units of 1/SCALE (finer than the resolution of a reading,
        // which is an average of 5 ADC samples: 1/(5*4095)). No floating point in the knobs thread.
        constexpr std::uint32_t SCALE = 65535;

        // start over before the sums could overflow: sumOfSquares < MAX_SAMPLES * SCALE^2 < 2^24 * 2^32 = 2^56
        // (2^24 samples = about 93 hours of 20 ms ticks)
        constexpr std::uint32_t MAX_SAMPLES = 1u << 24;

        struct Accumulator {
            std::uint64_t sum = 0;
            std::uint64_t sumOfSquares = 0;
            std::uint32_t min = SCALE;
            std::uint32_t max = 0;
            std::uint32_t last = 0;
        };

        // written by the knobs thread, read and reset by the HTTP server (loop task)
        std::mutex mutex;
        std::array<Accumulator, 4> accumulators;
        std::uint32_t samples = 0;

        void reset() {
            for (Accumulator& accumulator : accumulators) {
                const std::uint32_t last = accumulator.last;
                accumulator = {};
                accumulator.last = last;
            }
            samples = 0;
        }

        void collect(const std::array<fixed64, 4>& readings) {
            std::lock_guard<std::mutex> guard(mutex);
            if (samples >= MAX_SAMPLES)
                reset();
            for (int i=0;i<4;i++) {
                const std::uint32_t value = constrain<std::int64_t>(std::round(readings[i] * (std::int32_t)SCALE), 0, SCALE);
                Accumulator& accumulator = accumulators[i];
                accumulator.sum += value;
                accumulator.sumOfSquares += (std::uint64_t)value * value;
                accumulator.min = std::min(accumulator.min, value);
                accumulator.max = std::max(accumulator.max, value);
                accumulator.last = value;
            }
            samples++;
        }

    }


    // Floating point only here - on request of the setup wizard (HTTP server), not in the knobs thread
    RawStatistics getRawStatistics(bool reset) {
        RawStatistics result;
        const hardware::AnalogReadings analog = hardware::getAnalogReadings();
        std::lock_guard<std::mutex> guard(statistics::mutex);
        constexpr double scale = statistics::SCALE;
        result.samples = statistics::samples;
        for (int i=0;i<4;i++) {
            const statistics::Accumulator& accumulator = statistics::accumulators[i];
            result.enabled[i] = analog.potentiometersEnabled[i];
            result.last[i] = accumulator.last / scale;
            if (statistics::samples == 0) {
                result.min[i] = result.max[i] = result.mean[i] = result.last[i];
                result.deviation[i] = 0;
                continue;
            }
            // in units of 1/SCALE; the sums (< 2^56) are converted to double with a relative error of 2^-53
            const double mean = (double)accumulator.sum / statistics::samples;
            const double variance = (double)accumulator.sumOfSquares / statistics::samples - mean * mean;
            result.min[i] = accumulator.min / scale;
            result.max[i] = accumulator.max / scale;
            result.mean[i] = mean / scale;
            result.deviation[i] = variance > 0 ? std::sqrt(variance) / scale : 0;
        }
        if (reset)
            statistics::reset();
        return result;
    }


    void check(bool force) {
        // the knobs thread keeps the analog buffers fresh (thermistors included);
        // without potentiometers the temperature module refreshes them on its own
        if (hardware::hasPotentiometers())
            hardware::refreshAnalogInputs();
        const std::array<fixed64, 4> readings = hardware::getAnalogReadings().potentiometers;
        statistics::collect(readings);
        fixed64 md = maxAbsDifference<fixed64, fixed32_c>(readings, knobsAmortisation);
        fixed64 cReduction = force ? (fixed32_c)1 : reduction;
        fixed64 opReduction = 1 - cReduction;
        opReduction *= sqr<fixed64>(1-md);
        cReduction = 1 - opReduction;
        for (int i=0;i<4;i++)
            knobsAmortisation[i] = cReduction * readings[i] + opReduction * knobsAmortisation[i];
        checkIfKnobsMoved(knobsAmortisation, force);
    }


    void init() {
        check(true);
        for (int i=0;i<20;i++) {
            delay(5);
            check(false);
        }
    }


    void checkTimer() {
        check(false);
    }


}
