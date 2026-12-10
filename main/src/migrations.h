#pragma once

#include "lib/ArduinoJson/ArduinoJson.h"

namespace migrations {

    bool migrate(JsonVariant configuration, const JsonVariantConst configSchema);

}

