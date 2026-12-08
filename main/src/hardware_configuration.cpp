#include "hardware_configuration.h"
#include "logs.h"
#include <cstdint>
#include <mutex>
#include <utility>

namespace hardware {


	void pullUpDelay() {
		delayMicroseconds(RELAXATION_PULL_DELAY);
	}


	// vTaskDelay(1) ends at the next tick (0..1 ms), so it is repeated until the minimal time has passed
	void relaxationDelay() {
		const unsigned long start = micros();
		do vTaskDelay(1); while (micros() - start < RELAXATION_DELAY_US);
	}


	std::pair<unsigned, unsigned> checkPin(int pin) {
		bool analogPin = pin >= 2 && pin <= 4;
		pinMode(pin, INPUT_PULLDOWN);
		pullUpDelay();
		unsigned v1 = analogPin ? analogRead(pin) : (ANALOG_READ_MAX * digitalRead(pin));
		pinMode(pin, INPUT_PULLUP);
		pullUpDelay();
		unsigned v2 = analogPin ? analogRead(pin) : (ANALOG_READ_MAX * digitalRead(pin));
		return {v1, v2};
	}


	// it just checks if a pin is not h/z
	bool analogHasPotentiometer(int pin) {
		auto v = checkPin(pin);
		return (v.first > ANALOG_READ_MAX * 0.1f) || (v.second < ANALOG_READ_MAX * 0.9f);
	}


	bool hasHz(int pin) {
		auto v = checkPin(pin);
		return (v.first < ANALOG_READ_MAX * 0.1f) && (v.second > ANALOG_READ_MAX * 0.9f);
	}


	bool hasLow(int pin) {
		auto v = checkPin(pin);
		return (v.first < ANALOG_READ_MAX * 0.1f) && (v.second < ANALOG_READ_MAX * 0.1f);
	}


	bool hasHigh(int pin) {
		auto v = checkPin(pin);
		return (v.first > ANALOG_READ_MAX * 0.9f) && (v.second > ANALOG_READ_MAX * 0.9f);
	}


	bool pinsAreConnected(int a, int b) {
		if (a == b) return true;

		pinMode(a, INPUT_PULLUP);
		pinMode(b, INPUT_PULLUP);
		pullUpDelay();
		bool v1a = digitalRead(a);
		bool v1b = digitalRead(b);

		pinMode(a, INPUT_PULLDOWN);
		pinMode(b, INPUT_PULLDOWN);
		pullUpDelay();
		bool v2a = !digitalRead(a);
		bool v2b = !digitalRead(b);

		bool result = false;

		if (v1a && v2a) { // if pin a has HZ
			pinMode(a, OUTPUT);
			digitalWrite(a, HIGH);
			pullUpDelay();
			result = digitalRead(b);
		} else if (v1b && v2b) { // if pin b has HZ
			pinMode(b, OUTPUT);
			digitalWrite(b, HIGH);
			pullUpDelay();
			result = digitalRead(a);
		} else {
			result = v1a == v1b && v2a == v2b && v1a == v2a;
		}

		pinMode(a, INPUT);
		pinMode(b, INPUT);

		return result;
	}


	fixed64 avgAnalog(int pin, unsigned count) {
		std::uint64_t sum = 0;
		for (unsigned i=0;i<count;i++)
			sum += analogRead(pin);
		return fixed64::fraction(sum, count);
	}


	// Access to the ADC and the selection pins (the multiplexer boards share them between the inputs).
	// Lock order: inputsMutex, then buffersMutex.
	std::mutex inputsMutex;
	// The buffers: written by refreshAnalogInputs(), read by getAnalogReadings() from other threads
	std::mutex buffersMutex;
	AnalogReadings buffers;
	// Used only under inputsMutex (static to keep it off the 2 KB stacks of the threads)
	AnalogRawReadings rawReadings;
	// Set in setup(), before the threads start
	bool potentiometersDetected = false;


	bool AnalogReadStep::hasSelectionPins() const {
		return hz_pins.size() || low_pins.size() || high_pins.size();
	}


	// Sets only the selection pins; pinMode() on the read pins is avoided here because it would detach the ADC
	// from the pin (and analogRead() would have to configure it again on every read)
	void AnalogReadStep::select() const {
		for (auto& pin : hz_pins)
			pinMode(pin, INPUT);
		for (auto& pin : high_pins) {
			pinMode(pin, OUTPUT);
			digitalWrite(pin, HIGH);
		}
		for (auto& pin : low_pins) {
			pinMode(pin, OUTPUT);
			digitalWrite(pin, LOW);
		}
	}


	void AnalogReadStep::setInput() const {
		for (auto& pin : read_pins)
			pinMode(pin, INPUT);
		select();
		for (auto& pin : read_pins)
			pinMode(pin, INPUT);
	}


	unsigned HardwareConfiguration::channelsCount() const {
		unsigned count = 0;
		for (const auto& step : analogSteps)
			count += step.read_pins.size();
		return count;
	}


	int HardwareConfiguration::channelPin(int channel) const {
		if (channel < 0) return -1;
		for (const auto& step : analogSteps) {
			if ((unsigned)channel < step.read_pins.size())
				return step.read_pins[channel];
			channel -= step.read_pins.size();
		}
		return -1;
	}


	bool HardwareConfiguration::channelAvailable(int channel) const {
		return channel >= 0 && (unsigned)channel < analogAvailable.size() && analogAvailable[channel];
	}


	void detectEveryChannel(const HardwareConfiguration& configuration, AnalogAvailability& available) {
		for (const auto& step : configuration.analogSteps) {
			step.setInput();
			relaxationDelay();
			for (auto pin : step.read_pins)
				available.push_back(analogHasPotentiometer(pin));
		}
	}


	void assumeAllChannels(const HardwareConfiguration& configuration, AnalogAvailability& available) {
		const unsigned count = configuration.channelsCount();
		for (unsigned i=0;i<count;i++)
			available.push_back(true);
	}


	void aggregateDirect(const HardwareConfiguration& configuration, const AnalogRawReadings& raw, AnalogReadings& result) {
		for (int i=0;i<4;i++) {
			const int potentiometer = configuration.directPotentiometers[i];
			const int thermistor = configuration.directThermistors[i];
			result.potentiometersEnabled[i] = configuration.channelAvailable(potentiometer);
			result.thermistorsEnabled[i] = configuration.channelAvailable(thermistor);
			result.potentiometers[i] = result.potentiometersEnabled[i] ? raw[potentiometer] : (fixed64)0;
			result.thermistors[i] = result.thermistorsEnabled[i] ? raw[thermistor] : (fixed64)0;
		}
	}


	String analogCodeDirect(const HardwareConfiguration& configuration, const AnalogReadings&) {
		int pins[8];
		for (int i=0;i<4;i++) {
			const int potentiometer = configuration.directPotentiometers[i];
			const int thermistor = configuration.directThermistors[i];
			pins[i] = configuration.channelAvailable(potentiometer) ? configuration.channelPin(potentiometer) : 0;
			pins[i+4] = configuration.channelAvailable(thermistor) ? configuration.channelPin(thermistor) : 0;
		}
		char buffer[32] = {0};
		snprintf(buffer, sizeof(buffer), "p%02d%02d%02d%02dt%02d%02d%02d%02d",
			pins[0], pins[1], pins[2], pins[3], pins[4], pins[5], pins[6], pins[7]);
		return String(buffer);
	}


	String analogCodeSteps(const HardwareConfiguration& configuration, const AnalogReadings& readings) {
		unsigned availableMask = 0;
		for (unsigned i=0;i<configuration.analogAvailable.size();i++)
			if (configuration.analogAvailable[i])
				availableMask |= 1u << i;
		unsigned potentiometersMask = 0;
		unsigned thermistorsMask = 0;
		for (int i=0;i<4;i++) {
			if (readings.potentiometersEnabled[i]) potentiometersMask |= 1u << i;
			if (readings.thermistorsEnabled[i]) thermistorsMask |= 1u << i;
		}
		char buffer[32] = {0};
		snprintf(buffer, sizeof(buffer), "s%02uc%02ua%04xp%xt%x",
			(unsigned)configuration.analogSteps.size(), configuration.channelsCount(),
			availableMask, potentiometersMask, thermistorsMask);
		return String(buffer);
	}


	// Caller holds inputsMutex
	void refreshLocked() {
		const HardwareConfiguration& hw = *configuration;
		rawReadings.clear();
		unsigned channel = 0;
		for (const auto& step : hw.analogSteps) {
			bool anyAvailable = false;
			for (unsigned i=0;i<step.read_pins.size();i++)
				anyAvailable |= hw.channelAvailable(channel + i);
			if (anyAvailable) {
				// TODO: the multiplexer boards were not tested after the multiplexer switching was added to the
				// reads (before it all inputs read the channel selected last at boot). Remove this comment after
				// testing on a multiplexer board.
				if (step.hasSelectionPins())
					step.select();
				relaxationDelay();
			}
			for (auto pin : step.read_pins) {
				rawReadings.push_back(hw.channelAvailable(channel)
					? avgAnalog(pin, ANALOG_SAMPLES) * fixed64::fraction(1, ANALOG_READ_MAX)
					: (fixed64)0);
				channel++;
			}
		}
		AnalogReadings result;
		hw.aggregate(hw, rawReadings, result);
		result.valid = true;
		result.timestamp = millis();
		std::lock_guard<std::mutex> guard(buffersMutex);
		buffers = result;
	}


	void refreshAnalogInputs() {
		std::lock_guard<std::mutex> guard(inputsMutex);
		refreshLocked();
	}


	void refreshAnalogInputsIfOlderThan(unsigned long maxAgeMs) {
		std::lock_guard<std::mutex> guard(inputsMutex);
		{
			std::lock_guard<std::mutex> buffersGuard(buffersMutex);
			if (buffers.valid && millis() - buffers.timestamp <= maxAgeMs)
				return;
		}
		refreshLocked();
	}


	AnalogReadings getAnalogReadings() {
		std::lock_guard<std::mutex> guard(buffersMutex);
		return buffers;
	}


	bool hasPotentiometers() {
		return potentiometersDetected;
	}


	bool HardwareConfiguration::available() const {
		for (auto pin : requires_potentiometers)
			if (!analogHasPotentiometer(pin)) return false;
		for (auto pin : requires_hz)
			if (!hasHz(pin)) return false;
		for (auto pin : requires_lo)
			if (!hasLow(pin)) return false;
		for (auto pin : requires_hi)
			if (!hasHigh(pin)) return false;
		int shorted_size = requires_shorted.size();
		delay(5);
		for (int i=0;i<shorted_size;i++)
			pinMode(requires_shorted[i], INPUT);
		for (int i=0;i<shorted_size;i++)
			for (int j=i+1;j<shorted_size;j++)
				if (!pinsAreConnected(requires_shorted[i], requires_shorted[j]))
					return false;
		int not_shorted_size = requires_not_shorted.size();
		delay(5);
		for (int i=0;i<not_shorted_size;i++)
			pinMode(requires_not_shorted[i], INPUT);
		for (int i=0;i<not_shorted_size;i++)
			for (int j=i+1;j<not_shorted_size;j++)
				if (pinsAreConnected(requires_not_shorted[i], requires_not_shorted[j]))
					return false;
		return true;
	}

	void HardwareConfiguration::setup() {
		pinMode(fanPin, OUTPUT);
		pinMode(resetPin, INPUT_PULLUP);
		analogAvailable.clear();
		detect(*this, analogAvailable);
		// one entry per channel; the channels a detection function skipped are unavailable
		analogAvailable.resize(channelsCount());
		refreshAnalogInputs();
		const AnalogReadings readings = getAnalogReadings();
		potentiometersDetected = false;
		for (bool enabled : readings.potentiometersEnabled)
			potentiometersDetected |= enabled;
	}


	String HardwareConfiguration::getCode() const {
		char buffer[64] = {0};
		snprintf(buffer, sizeof(buffer), "%s@f%02dr%02d", name, fanPin, resetPin);
		String result(buffer);
		result += analogCode(*this, getAnalogReadings());
		snprintf(buffer, sizeof(buffer), "o%02d%02d%02d%02d", outputs[0], outputs[1], outputs[2], outputs[3]);
		result += buffer;
		return result;
	}


	HardwareConfiguration* configuration;

	void detectHardware() {
		analogReadResolution(12);

		unsigned size = std::end(configurations) - std::begin(configurations);

		int available = -1;

		for (int i=0;i<size;i++) {
			if (configurations[i]->available()) {
				if (available < 0) available = i;
				else {
					logs::logger.print("Error: detected at least two possible configurations: ");
					logs::logger.print(configurations[available]->name);
					logs::logger.print(" and ");
					logs::logger.println(configurations[i]->name);
				}
			}
		}

		if (available < 0) {
			available = 0;
			logs::logger.println("Cannot detect hardware properly");
		}

		logs::logger.print("Chosen configuration: ");
		logs::logger.println(configurations[available]->name);

		configuration = configurations[available];
		configuration->setup();
	}

}

