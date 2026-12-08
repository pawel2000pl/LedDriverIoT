#include "../hardware_configuration.h"


namespace hardware {

	HardwareConfiguration multiplexer3 = {
		.name = "multiplexer3",
		.fanPin = 4,
		.resetPin = 5,
		.analogSteps = {
			AnalogReadStep{
				.read_pins = {2},
				.hz_pins = {},
				.low_pins = {6, 7, 21},
				.high_pins = {},
			},
			AnalogReadStep{
				.read_pins = {2},
				.hz_pins = {},
				.low_pins = {7, 21},
				.high_pins = {6},
			},
			AnalogReadStep{
				.read_pins = {2},
				.hz_pins = {},
				.low_pins = {6, 21},
				.high_pins = {7},
			},
			AnalogReadStep{
				.read_pins = {2},
				.hz_pins = {},
				.low_pins = {21},
				.high_pins = {6, 7},
			},
		},
		.directThermistors = {0, 1, 2, 3},
		.outputs = {20, 8, 9, 10},

		.requires_potentiometers = {2},
		.requires_hz = {6, 7, 21},
		.requires_hi = {3},
		.requires_not_shorted = {6, 7, 10, 21}
	};

}
