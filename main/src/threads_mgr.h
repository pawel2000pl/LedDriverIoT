#pragma once

#include <Arduino.h>

namespace threads_mgr {

    // Pauses the threads (knobs, shutdown, animations) for its lifetime, e.g. to update the configuration.
    // The constructor waits until none of them is inside its handler.
    // Not recursive; do not start or stop an animation while holding it (that waits for the animation thread).
    class SettingsLock {

        public:

            SettingsLock();
            ~SettingsLock();
            SettingsLock(const SettingsLock&) = delete;
            SettingsLock& operator=(const SettingsLock&) = delete;

    };

    void attachTimer();

}
