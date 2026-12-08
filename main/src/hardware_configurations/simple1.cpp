#include "../hardware_configuration.h"


namespace hardware {

	HardwareConfiguration simple1 = {
		.name = "simple1",
		.fanPin = 21,
		.resetPin = 5,
		.analogSteps = {
			AnalogReadStep{
				.read_pins = {2, 3, 4},
				.hz_pins = {},
				.low_pins = {},
				.high_pins = {},
			},
		},
		.directPotentiometers = {0, 1, 2, NO_ANALOG_CHANNEL},

		.outputs = {20, 8, 9, 10},

		.requires_shorted = {6, 7, 21}
	};

}
