#pragma once

#include <Arduino.h>
#include <array>

#include "lib/ArduinoJson/ArduinoJson.h"

#include "inplace_vector.h"
#include "common_types.h"
#include "json_utils.h"

#define ANALOG_READ_MAX 4095
// number of ADC samples averaged for every read pin
#define ANALOG_SAMPLES 5
// minimal time between setting the selection pins and reading (the real delay is up to one tick longer)
#define RELAXATION_DELAY_US 1000
#define RELAXATION_PULL_DELAY 5000

#define ANALOG_STEPS_CAPACITY 8
#define ANALOG_READ_PINS_CAPACITY 4
#define ANALOG_CHANNELS_CAPACITY 16
#define NO_ANALOG_CHANNEL -1

namespace hardware {

	// One step of the analog read: set the selection pins, wait, read all read pins.
	// Every read pin of every step is one raw channel; channels are numbered in the order of the steps
	// and of the read pins inside a step.
	struct AnalogReadStep {
		inplace_vector<char, ANALOG_READ_PINS_CAPACITY> read_pins;
		inplace_vector<char, 4> hz_pins;
		inplace_vector<char, 4> low_pins;
		inplace_vector<char, 4> high_pins;

		void select() const;
		void setInput() const;
		bool hasSelectionPins() const;
	};


	// Raw values of the channels (0..1, average of ANALOG_SAMPLES samples); 0 for an unavailable channel
	using AnalogRawReadings = inplace_vector<fixed64, ANALOG_CHANNELS_CAPACITY>;
	// Channels detected at boot
	using AnalogAvailability = inplace_vector<bool, ANALOG_CHANNELS_CAPACITY>;


	// The common format of the analog inputs (0..1), produced by the aggregation of the raw channels
	struct AnalogReadings {
		std::array<fixed64, 4> potentiometers = {0, 0, 0, 0};
		std::array<fixed64, 4> thermistors = {0, 0, 0, 0};
		std::array<bool, 4> potentiometersEnabled = {false, false, false, false};
		std::array<bool, 4> thermistorsEnabled = {false, false, false, false};
		bool valid = false; // false until the first refresh
		unsigned long timestamp = 0; // millis() of the refresh
	};


	struct HardwareConfiguration;

	// Detection of the channels at boot: one entry per raw channel
	using AnalogDetection = void (*)(const HardwareConfiguration& configuration, AnalogAvailability& available);
	// Raw channels -> potentiometers and thermistors (values and enabled flags)
	using AnalogAggregation = void (*)(const HardwareConfiguration& configuration, const AnalogRawReadings& raw, AnalogReadings& result);
	// The part of the hardware code describing the analog inputs
	using AnalogCode = String (*)(const HardwareConfiguration& configuration, const AnalogReadings& readings);

	// Every channel is tested separately (pull-up / pull-down); for boards where it makes sense
	void detectEveryChannel(const HardwareConfiguration& configuration, AnalogAvailability& available);
	// No detection, every channel is read
	void assumeAllChannels(const HardwareConfiguration& configuration, AnalogAvailability& available);
	// Copies the channels selected by directPotentiometers / directThermistors
	void aggregateDirect(const HardwareConfiguration& configuration, const AnalogRawReadings& raw, AnalogReadings& result);
	// "pPPPPPPPPtTTTTTTTT" - the read pin of every input (00 = none or not detected)
	String analogCodeDirect(const HardwareConfiguration& configuration, const AnalogReadings& readings);
	// "sSScCCaAAAApPtT" - steps, channels, available channels, enabled potentiometers, enabled thermistors (hex masks)
	String analogCodeSteps(const HardwareConfiguration& configuration, const AnalogReadings& readings);


	struct HardwareConfiguration {
		const char* name;
		char fanPin;
		char resetPin;

		inplace_vector<AnalogReadStep, ANALOG_STEPS_CAPACITY> analogSteps = {};
		// raw channel of every input for aggregateDirect / analogCodeDirect (NO_ANALOG_CHANNEL = none)
		std::array<signed char, 4> directPotentiometers = {NO_ANALOG_CHANNEL, NO_ANALOG_CHANNEL, NO_ANALOG_CHANNEL, NO_ANALOG_CHANNEL};
		std::array<signed char, 4> directThermistors = {NO_ANALOG_CHANNEL, NO_ANALOG_CHANNEL, NO_ANALOG_CHANNEL, NO_ANALOG_CHANNEL};
		AnalogDetection detect = detectEveryChannel;
		AnalogAggregation aggregate = aggregateDirect;
		AnalogCode analogCode = analogCodeDirect;

		std::array<char, 4> outputs;

		inplace_vector<char, 24> requires_potentiometers = {};
		inplace_vector<char, 24> requires_hz = {};
		inplace_vector<char, 24> requires_lo = {};
		inplace_vector<char, 24> requires_hi = {};
		inplace_vector<char, 24> requires_shorted = {};
		inplace_vector<char, 24> requires_not_shorted = {};

		// filled in setup()
		AnalogAvailability analogAvailable = {};

		unsigned channelsCount() const;
		int channelPin(int channel) const;
		bool channelAvailable(int channel) const;

		bool available() const;
		void setup();
		String getCode() const;
	};

	void detectHardware();

	// Reads all steps and replaces the buffers
	void refreshAnalogInputs();
	// Refreshes the buffers only when they are older than maxAgeMs (or were never filled)
	void refreshAnalogInputsIfOlderThan(unsigned long maxAgeMs);
	// A copy of the buffers (no hardware access)
	AnalogReadings getAnalogReadings();
	// At least one potentiometer was detected (constant after detectHardware())
	bool hasPotentiometers();

	// definied in hardware_configurations/list.cpp
	extern inplace_vector<HardwareConfiguration*, 16> configurations;

	// definied in hardware_configuration.cpp
	extern HardwareConfiguration* configuration;

}
