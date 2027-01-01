#include <algorithm>
#include <cstring>
#include <functional>

#include <esp_timer.h>

#include "outputs.h"
#include "statistics.h"

namespace statistics {

    static std::array<TaskStatus_t, max_tasks> s_status;
    static std::array<TaskEntry, max_tasks> s_entries;
    static std::size_t s_count = 0;

    static configRUN_TIME_COUNTER_TYPE s_last_raw_total = 0;
    static std::uint64_t s_total = 0;
    static std::uint64_t s_window_start_total = 0;
    static std::uint64_t s_last_window_total = 0;

    static std::int64_t s_window_start_us = 0;
    static std::uint64_t s_last_window_us = 0;

    static bool s_too_many_tasks = false;

    static std::array<std::uint64_t, 4> s_output_on_times_us = {};


    static bool isAlive(UBaseType_t taskNumber, UBaseType_t statusCount) {
        for (UBaseType_t i = 0; i < statusCount; i++)
            if (s_status[i].xTaskNumber == taskNumber)
                return true;
        return false;
    }


    static TaskEntry* find(UBaseType_t taskNumber) {
        for (std::size_t i = 0; i < s_count; i++)
            if (s_entries[i].taskNumber == taskNumber)
                return &s_entries[i];
        return nullptr;
    }


    // Difference of two raw counter values, correct across a single wrap
    static std::uint64_t rawDelta(configRUN_TIME_COUNTER_TYPE current, configRUN_TIME_COUNTER_TYPE previous) {
        return (configRUN_TIME_COUNTER_TYPE)(current - previous);
    }


    // Must run in the same task as the HTTP server and well within the ~71 min counter wrap
    void sample(bool closeWindow) {
        // Before the tasks, which can end this function early
        const auto on_times = outputs::takeOnTimes();
        for (std::size_t i = 0; i < on_times.size(); i++)
            s_output_on_times_us[i] += on_times[i];

        configRUN_TIME_COUNTER_TYPE raw_total = 0;
        UBaseType_t status_count = uxTaskGetSystemState(s_status.data(), s_status.size(), &raw_total);
        s_too_many_tasks = (status_count == 0);
        if (s_too_many_tasks)
            return; // the array is too small - increase max_tasks

        s_total += rawDelta(raw_total, s_last_raw_total);
        s_last_raw_total = raw_total;

        // Drop deleted tasks first, so there is always room for the new ones (status_count <= max_tasks)
        std::size_t alive_count = 0;
        for (std::size_t i = 0; i < s_count; i++)
            if (isAlive(s_entries[i].taskNumber, status_count))
                s_entries[alive_count++] = s_entries[i];
        s_count = alive_count;

        for (UBaseType_t i = 0; i < status_count; i++) {
            const TaskStatus_t& status = s_status[i];
            TaskEntry* entry = find(status.xTaskNumber);
            if (entry == nullptr) {
                if (s_count >= s_entries.size())
                    continue;
                // A task created after the previous sample - its counter started from 0
                entry = &s_entries[s_count++];
                *entry = TaskEntry{};
                entry->taskNumber = status.xTaskNumber;
                std::strncpy(entry->name, status.pcTaskName, sizeof(entry->name) - 1);
                entry->name[sizeof(entry->name) - 1] = 0;
            }
            entry->runTime += rawDelta(status.ulRunTimeCounter, entry->lastRawRunTime);
            entry->lastRawRunTime = status.ulRunTimeCounter;
            entry->minFreeStack = status.usStackHighWaterMark * sizeof(StackType_t);
            entry->stackBase = status.pxStackBase;
        }

        if (closeWindow) {
            for (std::size_t i = 0; i < s_count; i++) {
                TaskEntry& entry = s_entries[i];
                entry.lastWindowRunTime = entry.runTime - entry.windowStartRunTime;
                entry.windowStartRunTime = entry.runTime;
            }
            s_last_window_total = s_total - s_window_start_total;
            s_window_start_total = s_total;

            std::int64_t now_us = esp_timer_get_time();
            s_last_window_us = (std::uint64_t)(now_us - s_window_start_us);
            s_window_start_us = now_us;
        }
    }


    // Safe between the samples: entries are matched by taskNumber, not by the position
    void sortTasks() {
        std::sort(s_entries.data(), s_entries.data() + taskCount(), [](const TaskEntry& a, const TaskEntry& b) {
            return std::greater<>()(a.runTime, b.runTime);
        });
    }


    const std::array<TaskEntry, max_tasks>& tasks() {
        return s_entries;
    }


    std::size_t taskCount() {
        return s_count;
    }


    std::uint64_t totalRunTime() {
        return s_total;
    }


    std::uint64_t lastWindowTotalRunTime() {
        return s_last_window_total;
    }


    std::uint64_t lastWindowDurationUs() {
        return s_last_window_us;
    }


    const std::array<std::uint64_t, 4>& outputOnTimesUs() {
        return s_output_on_times_us;
    }


    bool tooManyTasks() {
        return s_too_many_tasks;
    }

}
