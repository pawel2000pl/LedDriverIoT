#include "modules.h"

#include "wifi.h"
#include "knobs.h"
#include "server.h"
#include "outputs.h"
#include "threads_mgr.h"
#include "configuration.h"
#include "default_color.h"
#include "timer_shutdown.h"

namespace modules {

    std::list<std::function<void()>> taskQueue;
    String webColorSpace;
    bool colorKnobEnabled;
    bool whiteKnobEnabled;


    void updateModules(JsonVariant configuration) {
        const threads_mgr::SettingsLock lock;
        knobs::updateConfiguration(configuration);
        default_color::updateConfiguration(configuration);
        outputs::updateConfiguration(configuration);
        wifi::updateConfiguration(configuration);
        server::updateConfiguration(configuration);
        timer_shutdown::updateConfiguration(configuration);
        webColorSpace = configuration["channels"]["webMode"].as<String>();
        colorKnobEnabled = configuration["hardware"]["enableColorKnob"].as<bool>();
        whiteKnobEnabled = configuration["hardware"]["enableWhiteKnob"].as<bool>();
    }


    void updateModules() {
        auto configuration = configuration::getConfiguration();
        updateModules(configuration);
    }


    void execTaskQueue() {
        if (!taskQueue.size()) return;
        delay(50);
        for (auto fun: taskQueue)
            fun();
        taskQueue.clear();
    }

}
