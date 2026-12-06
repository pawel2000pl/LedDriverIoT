#pragma once

#include <Arduino.h>

// Session of the setup wizard (resources/setup.html).
// The wizard controls the outputs directly (outputs::setDirectMode) - only one client at a time may do it,
// and the normal mode is restored when the client stops responding.
namespace setup_wizard {

    // no request from the wizard for this long -> the configuration is reloaded and the direct mode ends
    constexpr unsigned long WATCHDOG_TIMEOUT_MS = 90000;

    // true if the client with this token may control the wizard (and refreshes the watchdog),
    // false if another client is running the wizard
    bool acquire(const String& token);

    // called from the loop task
    void checkWatchdog();

}
