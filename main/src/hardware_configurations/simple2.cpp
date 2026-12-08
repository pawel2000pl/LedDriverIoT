#include "../hardware_configuration.h"


namespace hardware {

	HardwareConfiguration simple2 = {
		.name = "simple2",
		.fanPin = 21,
		.resetPin = 9,
		.analogSteps = {
			AnalogReadStep{
				.read_pins = {2, 3, 4},
				.hz_pins = {},
				.low_pins = {},
				.high_pins = {},
			},
		},
		.directPotentiometers = {0, 1, 2, NO_ANALOG_CHANNEL},

		.outputs = {5, 6, 7, 8},

		.requires_shorted = {10, 21}
	};

}
