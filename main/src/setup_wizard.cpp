#include "setup_wizard.h"

#include "logs.h"
#include "outputs.h"
#include "threads_mgr.h"
#include "configuration.h"

namespace setup_wizard {

    // Both are used only from the loop task (HTTP handlers and checkWatchdog())
    String ownerToken;
    unsigned long lastActivity = 0;


    bool sessionActive() {
        return outputs::isDirectMode() && millis() - lastActivity < WATCHDOG_TIMEOUT_MS;
    }


    bool acquire(const String& token) {
        if (sessionActive() && token != ownerToken)
            return false;
        ownerToken = token;
        lastActivity = millis();
        return true;
    }


    void checkWatchdog() {
        if (!outputs::isDirectMode() || millis() - lastActivity < WATCHDOG_TIMEOUT_MS)
            return;
        logs::logger.println("Setup wizard is not responding - restoring outputs");
        const auto configuration = configuration::getConfiguration();
        threads_mgr::setLock(true);
        outputs::updateConfiguration(configuration);
        threads_mgr::setLock(false);
    }

}
