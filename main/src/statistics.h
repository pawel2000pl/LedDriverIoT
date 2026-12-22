#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// Run-time statistics of FreeRTOS tasks and on-times of the outputs, accumulated in 64-bit counters.
//
// The FreeRTOS run-time counters are 32-bit (CONFIG_FREERTOS_RUN_TIME_COUNTER_TYPE_U32,
// the precompiled arduino-esp32 libraries cannot be reconfigured). With esp_timer as the
// clock (1 us resolution) they wrap after ~71.6 minutes, so percentages computed from the raw
// values become meaningless. sample() adds the differences since the previous call (unsigned
// subtraction stays correct across a single wrap) to 64-bit accumulators, so it has to be called
// more often than the wrap time. The 32-bit on-time counters of the outputs (outputs::takeOnTimes(),
// microseconds) have the same limit.
//
// Not thread-safe: all functions must be called from the same task. sample(true) is called
// periodically from loop() and the HTTP server (endpoints::sendStatistics) runs in loop() too.

namespace statistics {

    constexpr std::size_t max_tasks = 24;

    struct TaskEntry {
        UBaseType_t taskNumber = 0;                       // unique, unlike task handles which can be reused
        char name[configMAX_TASK_NAME_LEN] = {0};
        configRUN_TIME_COUNTER_TYPE lastRawRunTime = 0;   // raw FreeRTOS counter from the previous sample
        std::uint64_t runTime = 0;                        // accumulated since the task was created
        std::uint64_t windowStartRunTime = 0;             // runTime when the current window started
        std::uint64_t lastWindowRunTime = 0;              // run time within the last closed window
        std::uint32_t minFreeStack = 0;                   // stack high water mark in bytes
        void* stackBase = nullptr;
    };

    // Reads the current FreeRTOS counters and updates the accumulators.
    // closeWindow = true ends the current measurement window (used by the periodic call),
    // false only refreshes the totals (used right before generating a report).
    void sample(bool closeWindow);

    const std::array<TaskEntry, max_tasks>& tasks();
    std::size_t taskCount();
    void sortTasks();

    std::uint64_t totalRunTime();             // in run-time counter units, since boot
    std::uint64_t lastWindowTotalRunTime();   // in run-time counter units
    std::uint64_t lastWindowDurationUs();     // measured with esp_timer, 0 before the first closed window

    // On-time (PWM active) of each physical output in microseconds, since boot
    const std::array<std::uint64_t, 4>& outputOnTimesUs();

    // True when the last sample failed because there are more tasks than max_tasks
    bool tooManyTasks();

}
