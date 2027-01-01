#include "outputs.h"

#include <mutex>

#include "constrain.h"
#include "json_utils.h"
#include "conversions.h"
#include "ledc_driver.h"
#include "time64.h"
#include "filter_functions.h"
#include "hardware_configuration.h"


// weights of the filter functions (-1 .. 1)
std::vector<float> toFloatVector(const JsonVariantConst source) {
    std::vector<float> result;
    unsigned size = source.size();
    result.reserve(size);
    for (unsigned i = 0; i < size; i++)
        result.push_back(jsonConstrained<float>(source[i], -1, 1));
    return result;
}


namespace outputs {

    fixed32_c hue = 0;
    fixed32_c saturation = 0;
    fixed32_c value = 0;
    fixed32_c white = 0;

    fixed32_c hue_offset = 0;
    fixed32_c saturation_scale = 1;
    fixed32_c value_scale = 1;
    fixed32_c white_scale = 1;

    bool invertOutputs = 0;
    int phaseMode = 0;
    fixed32_c gateLoadingTime = 0;
    ColorChannels scaling = {1.0f, 1.0f, 1.0f, 1.0f};
    std::array<unsigned, 4> transistorConnections;

    // The normal mode is the default - the direct mode is turned on only by the setup wizard
    volatile bool directMode = false;
    // writeOutput() (animation thread) and writeDirect() / setDirectMode() (HTTP server) must not interleave,
    // otherwise a normal write started before switching the mode could overwrite the direct output
    std::mutex outputMutex;

    // On-time counters, guarded by outputMutex
    struct OnTimeCounter {
        std::uint32_t duty = 0;      // current duty, 0 .. LEDC_PERIOD-1
        std::uint32_t onTime = 0;    // microseconds
        std::uint32_t remainder = 0; // part of a microsecond not yet added to onTime, in 1/LEDC_PERIOD us
    };
    std::array<OnTimeCounter, 4> onTimeCounters;
    std::uint32_t lastOnTimeUpdate = 0; // lower 32 bits of micros64(), only differences are used

    namespace filters {
        MixedFunction outputRed;
        MixedFunction outputGreen;
        MixedFunction outputBlue;
        MixedFunction outputWhite;
        MixedFunction globalOutput;
    }

    // Adds the time since the previous call with the current duties; call it with outputMutex locked, before changing the duties
    static void updateOnTimes() {
        const std::uint32_t now = (std::uint32_t)micros64();
        const std::uint32_t elapsed = now - lastOnTimeUpdate;
        lastOnTimeUpdate = now;
        for (OnTimeCounter& counter : onTimeCounters) {
            const std::uint64_t product = (std::uint64_t)elapsed * counter.duty + counter.remainder;
            counter.onTime += (std::uint32_t)(product / LEDC_PERIOD);
            counter.remainder = (std::uint32_t)(product % LEDC_PERIOD);
        }
    }


    std::array<std::uint32_t, 4> takeOnTimes() {
        std::lock_guard<std::mutex> guard(outputMutex);
        updateOnTimes();
        std::array<std::uint32_t, 4> result;
        for (int i = 0; i < 4; i++) {
            result[i] = onTimeCounters[i].onTime;
            onTimeCounters[i].onTime = 0;
        }
        return result;
    }


    unsigned getOutputChannel(unsigned output) {
        return output < transistorConnections.size() ? transistorConnections[output] : 4;
    }


    void updateConfiguration(const JsonVariantConst configuration) {
        const auto filters = configuration["filters"];
        const auto outputFilters = filters["outputFilters"];

        filters::outputRed = mixFilterFunctions(toFloatVector(outputFilters["red"]));
        filters::outputGreen = mixFilterFunctions(toFloatVector(outputFilters["green"]));
        filters::outputBlue = mixFilterFunctions(toFloatVector(outputFilters["blue"]));
        filters::outputWhite = mixFilterFunctions(toFloatVector(outputFilters["white"]));
        filters::globalOutput = mixFilterFunctions(toFloatVector(filters["globalOutputFilters"]));

        const auto hardwareConfiguration = configuration["hardware"];
        // 0 - no phase shift, 1..3 - see getPhases()
        phaseMode = jsonConstrained<int>(hardwareConfiguration["phaseMode"], 0, 3);
        // above 10 us the period correction (ledc::addGateLoadingTime) could divide by zero
        gateLoadingTime = jsonFixed32(hardwareConfiguration["gateLoadingTime"], 0, 10);
        invertOutputs = hardwareConfiguration["invertOutputs"].as<bool>();
        unsigned outputFrequency = jsonConstrained<unsigned>(hardwareConfiguration["frequency"], 1000, 32000);
        ledc::checkNewFrequency(outputFrequency);

        const auto scalingJson = configuration["hardware"]["scaling"];
        scaling[0] = jsonFixed32(scalingJson["red"], 0, 1);
        scaling[1] = jsonFixed32(scalingJson["green"], 0, 1);
        scaling[2] = jsonFixed32(scalingJson["blue"], 0, 1);
        scaling[3] = jsonFixed32(scalingJson["white"], 0, 1);

        const auto transistorConfiguration = configuration["hardware"]["transistorConfiguration"];
        char key[] = {'o', 'u', 't', 'p', 'u', 't', ' ', '#', 0};
        int idx;
        for (idx = 0; key[idx] != '#'; idx++);
        for (int i = 0; i < 4; i++) {
            key[idx] = '0' + i;
            // 0..3 - color channel, 4 (and anything else) - not connected
            const int selectedChannel = transistorConfiguration[(const char*)key].as<int>();
            transistorConnections[i] = selectedChannel >= 0 && selectedChannel <= 4 ? selectedChannel : 4;
        }

        // A new configuration (also the unchanged one, sent when the setup wizard is cancelled) ends the direct mode
        setDirectMode(false);
        writeOutput();
    }


    void setDirectMode(bool enabled) {
        std::lock_guard<std::mutex> guard(outputMutex);
        directMode = enabled;
    }


    bool isDirectMode() {
        return directMode;
    }


    void writeDirect(const std::array<unsigned, 4>& duty, bool invert, unsigned frequency) {
        std::lock_guard<std::mutex> guard(outputMutex);
        if (!directMode) return;
        ledc::checkNewFrequency(frequency);
        updateOnTimes();
        for (int i = 0; i < 4; i++)
            onTimeCounters[i].duty = ledc::setChannelDuty(hardware::configuration->outputs[i], i, duty[i], 0, invert);
    }


    ColorChannels getPeriods(const ColorChannels& values) {
        ColorChannels periods;
        for (int i = 0; i < 4; i++)
            periods[i] = ledc::addGateLoadingTime(values[i], gateLoadingTime);
        return periods;
    }


    ColorChannels getPhases(const ColorChannels& values) {
        ColorChannels phases = {0, 0, 0, 0};
        fixed32_c k = 0;
        switch (phaseMode) {
            case 1:
                for (int i = 0; i < 4; i++)
                    phases[i] = (1 - values[i]) / 2;
                break;
            case 3:
                k += values[3];
                // fall through
            case 2:
                for (int i = 0; i < 3; i++)
                    k += values[i];
                if (k == 0) break;
                k = 1 / k;
                fixed32_c sum = 0;
                for (int i = 0; i < 4; i++)
                    if (values[i] != 0) {
                        sum = sum.fmod1();
                        phases[i] = sum;
                        sum += values[i] * k;
                    }
                break;
        }
        return phases;
    }


    ColorChannels switchToTransistors(const ColorChannels& values) {
        ColorChannels results;
        for (int i = 0; i < 4; i++) {
            unsigned tc = transistorConnections[i];
            results[i] = tc < 4 ? values[tc] : (fixed32_c)0;
        }
        return results;
    }


    void writeOutput() {
        std::lock_guard<std::mutex> guard(outputMutex);
        if (directMode) return;
        fixed32_c r, g, b, w;
        hsvToRgb(hue + hue_offset, saturation * saturation_scale, value * value_scale, r, g, b);
        w = white * white_scale;
        ColorChannels filteredValues = {
            filters::outputRed(filters::globalOutput(r)) * scaling[0],
            filters::outputGreen(filters::globalOutput(g)) * scaling[1],
            filters::outputBlue(filters::globalOutput(b)) * scaling[2],
            filters::outputWhite(filters::globalOutput(w)) * scaling[3]};
        ColorChannels periods = switchToTransistors(getPeriods(filteredValues));
        ColorChannels phases = switchToTransistors(getPhases(filteredValues));
        updateOnTimes();
        for (int i = 0; i < 4; i++)
            onTimeCounters[i].duty = ledc::setChannel(
                hardware::configuration->outputs[i],
                i,
                periods[i],
                phases[i],
                invertOutputs);
    }


    void setColor(const ColorChannels& channels) {
        hue = channels[0];
        saturation = channels[1];
        value = channels[2];
        white = channels[3];
    }


    void setBrightness(fixed32_c newValue, fixed32_c newWhite) {
        value = newValue;
        white = newWhite;
    }


    ColorChannels getColor() {
        return {hue, saturation, value, white};
    }


    void setDistortion(const ColorChannels& channels) {
        hue_offset = channels[0];
        saturation_scale = channels[1];
        value_scale = channels[2];
        white_scale = channels[3];
    }


    ColorChannels getDistortion() {
        return {hue_offset, saturation_scale, value_scale, white_scale};
    }


    ColorChannels makeDistortion(const ColorChannels& expected_color) {
        hue_offset = ((hue + hue_offset) - expected_color[0]).fmod1();
        saturation_scale = constrain<fixed32_c>(expected_color[1] ? (saturation * saturation_scale) / expected_color[1] : fixed32_c(1), 0, 15);
        value_scale = constrain<fixed32_c>(expected_color[2] ? (value * value_scale) / expected_color[2] : fixed32_c(1), 0, 15);
        white_scale = constrain<fixed32_c>(expected_color[3] ? (white * white_scale) / expected_color[3] : fixed32_c(1), 0, 15);
        setColor(expected_color);
        return getDistortion();
    }


    void applyCurrentDistortion() {
        hue = (hue + hue_offset).fmod1();
        saturation *= saturation_scale;
        value *= value_scale;
        white *= white_scale;
        setDistortion({0, 1, 1, 1});
    }


    ColorChannels getTailoredScaling() {
        fixed32_c r, g, b;
        hsvToRgb(hue, saturation, value, r, g, b);
        fixed32_c scale0 = constrain<fixed32_c>((fixed32_c)filters::outputRed(filters::globalOutput(r)) * scaling[0] / max<fixed32_c>(filters::outputRed(filters::globalOutput(1)), std::numeric_limits<fixed32_c>::min()), 0, 1);
        fixed32_c scale1 = constrain<fixed32_c>((fixed32_c)filters::outputGreen(filters::globalOutput(g)) * scaling[1] / max<fixed32_c>(filters::outputGreen(filters::globalOutput(1)), std::numeric_limits<fixed32_c>::min()), 0, 1);
        fixed32_c scale2 = constrain<fixed32_c>((fixed32_c)filters::outputBlue(filters::globalOutput(b)) * scaling[2] / max<fixed32_c>(filters::outputBlue(filters::globalOutput(1)), std::numeric_limits<fixed32_c>::min()), 0, 1);
        fixed32_c scale3 = constrain<fixed32_c>((fixed32_c)filters::outputWhite(filters::globalOutput(white)) * scaling[3] / max<fixed32_c>(filters::outputWhite(filters::globalOutput(1)), std::numeric_limits<fixed32_c>::min()), 0, 1);
        return {scale0, scale1, scale2, scale3};
    }

}
