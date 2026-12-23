#include <functional>
#include <mutex>
#include <cstring>
#include <array>

#include "threads_mgr.h"

#include "knobs.h"
#include "timer_shutdown.h"
#include "animations.h"

#define TASK_NAME_SIZE 16

namespace threads_mgr {

    class TaskThread {

        public:

            TaskThread(std::function<void()> handler, unsigned long int period=16, const char* name="")
             : runner(handler), period_ms(period), taskHandle(NULL) {
                unsigned len = strlen(name);
                if (len > TASK_NAME_SIZE) len = TASK_NAME_SIZE;
                for (unsigned i=0;i<len;i++)
                    task_name[i] = name[i];
                task_name[len] = 0;
                task_name[TASK_NAME_SIZE] = 0;
             }

            void init() {
                if (taskHandle) return;
                xTaskCreatePinnedToCore(
                    TaskThread::loop,     // Task function
                    task_name.data(),            // Task name
                    2048,                 // Stack size
                    (void*)this,          // Parameters
                    1,                    // Priority
                    &taskHandle,          // Task handle
                    0                     // Core 0
                );
            }

            // Waits for the current run of the handler to finish and prevents the next ones
            void pause() {
                runnerMutex.lock();
            }

            void resume() {
                runnerMutex.unlock();
            }

        private:

            // Held while the handler is running. One mutex per thread: with a shared one the knobs thread
            // (it sleeps while reading the potentiometers) would delay the animations.
            std::mutex runnerMutex;
            std::function<void()> runner;
            unsigned long int period_ms;
            TaskHandle_t taskHandle;
            std::array<char, TASK_NAME_SIZE+1> task_name;

            void execute() {
                {
                    std::lock_guard<std::mutex> guard(runnerMutex);
                    runner();
                }
                delay(std::max<long int>(period_ms - (millis() % period_ms), (period_ms >> 1) + 1));
            }

            static void loop(void* instance) {
                while (1) {
                    ((TaskThread*)instance)->execute();
                }
            }

    };


    // The order matters: SettingsLock waits for the slowest thread first, the animations are paused last
    std::array threads{
        TaskThread{knobs::checkTimer, 20, "knobs"},
        TaskThread{timer_shutdown::checkTimer, 20, "shutdown"},
        TaskThread{animations::checkTimer, 8, "animations"}
    };


    SettingsLock::SettingsLock() {
        for (TaskThread& thread : threads) thread.pause();
    }


    SettingsLock::~SettingsLock() {
        for (TaskThread& thread : threads) thread.resume();
    }


    void attachTimer() {
        for (TaskThread& thread : threads) thread.init();
    }

}
