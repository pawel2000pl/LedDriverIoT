#include <esp_system.h>
#include <esp_heap_caps.h>
#include <WiFi.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

#include "statistics.h"
#include "../statistics.h"
#include "../outputs.h"
#include "../time64.h"
#include "../temperature.h"
#include "../hardware_configuration.h"

namespace endpoints {

    static const unsigned max_size = 4 * 1024;
    static char buf[max_size] = {0};
    static unsigned size = 0;


    // Bounded append to buf; output that does not fit is truncated
    __attribute__((format(printf, 1, 2))) static void append(const char* format, ...) {
        if (size >= max_size - 1) return;
        va_list args;
        va_start(args, format);
        int written = vsnprintf(buf + size, max_size - size, format, args);
        va_end(args);
        if (written > 0)
            size = (size + written < max_size - 1) ? size + written : max_size - 1;
    }


    // 64-bit decimal formatting without relying on %llu support of the libc printf
    static const char* u64ToString(std::uint64_t value, char (&out)[21]) {
        char* p = out + sizeof(out) - 1;
        *p = 0;
        do {
            *--p = (char)('0' + (value % 10));
            value /= 10;
        } while (value);
        return p;
    }


    // Percentage with one decimal digit, "-" when the base is unknown
    static const char* percent(std::uint64_t part, std::uint64_t whole, char (&out)[16]) {
        if (whole == 0) {
            snprintf(out, sizeof(out), "-");
            return out;
        }
        unsigned permille = (unsigned)(part * 1000 / whole);
        snprintf(out, sizeof(out), "%u.%u%%", permille / 10, permille % 10);
        return out;
    }


    // Milliseconds as e.g. "17d 22h 54m 32s 048ms"
    static const char* formatDuration(std::uint64_t ms, char (&out)[32]) {
        const unsigned days = (unsigned)(ms / 86400000);
        const unsigned rest = (unsigned)(ms % 86400000);
        snprintf(
            out, sizeof(out), "%ud %02uh %02um %02us %03ums",
            days, rest / 3600000, rest / 60000 % 60, rest / 1000 % 60, rest % 1000);
        return out;
    }


    // Underlines the table header which starts at header_start and has just been appended
    static void appendTableSeparator(unsigned header_start) {
        const unsigned header_size = size - header_start;
        for (unsigned i = 0; i < header_size && size < max_size - 1; i++, size++)
            buf[size] = (buf[header_start + i] == '|') ? '+' : '-';
        buf[size - 1] = '\n';
    }


    // Uptime and the time with PWM active of each physical output
    static void appendOutputsInfo() {
        static const char* const channel_names[] = {"red", "green", "blue", "white", "-"};
        const std::uint64_t uptime_us = micros64();
        char ms_str[21];
        char duration_str[32];
        char percent_str[16];

        append("\n\n=== Outputs info ===\n");
        append(
            "Uptime: %s ms (%s)\n\n",
            u64ToString(uptime_us / 1000, ms_str), formatDuration(uptime_us / 1000, duration_str));

        const unsigned header_start = size;
        append("%-6s | %-7s | %14s | %24s | %6s\n", "Output", "Channel", "On time [ms]", "On time", "On %");
        appendTableSeparator(header_start);

        const auto& on_times = statistics::outputOnTimesUs();
        std::uint64_t total_on_times = 0;
        for (std::size_t i = 0; i < on_times.size(); i++) {
            const std::uint64_t on_ms = on_times[i] / 1000;
            total_on_times += on_times[i];
            append(
                "#%-5u | %-7s | %14s | %24s | %6s\n",
                (unsigned)i,
                channel_names[outputs::getOutputChannel(i)],
                u64ToString(on_ms, ms_str),
                formatDuration(on_ms, duration_str),
                percent(on_times[i], uptime_us, percent_str));
        }
        std::uint64_t total_on_ms = total_on_times / 1000;
        append(
            "total  | %-7s | %14s | %24s | %6s\n",
            "[all]",
            u64ToString(total_on_ms, ms_str),
            formatDuration(total_on_ms, duration_str),
            percent(total_on_times, uptime_us, percent_str));
        append("\nOn %% - on time / uptime\n");
    }


    // Degrees Celsius with one decimal digit
    static const char* formatTemperature(float celsius, char (&out)[24]) {
        if (!std::isfinite(celsius)) {
            snprintf(out, sizeof(out), "-");
            return out;
        }
        const int tenths = (int)std::lround(celsius * 10);
        const unsigned magnitude = (unsigned)std::abs(tenths);
        char number[16];
        snprintf(number, sizeof(number), "%s%u.%u", tenths < 0 ? "-" : "", magnitude / 10, magnitude % 10);
        snprintf(out, sizeof(out), "%6s C", number);
        return out;
    }


    // Current readings: the internal sensor and the thermistors
    static void appendTemperatureInfo() {
        temperature::TemperatureResults reads = temperature::readTemperatures();
        char temperature_str[24];
        append("\n\n=== Temperature info ===\n");
        append("Internal sensor:       \t%s\n", formatTemperature(reads.internal, temperature_str));
        for (std::size_t i = 0; i < reads.external.size(); i++)
            append(
                "Thermistor #%u:         \t%s\n",
                (unsigned)i,
                hardware::configuration->thermistors[i].enabled
                    ? formatTemperature(reads.external[i], temperature_str)
                    : "not connected");
        append("Maximum:               \t%s\n", formatTemperature(reads.max(), temperature_str));
    }


    // Radio diagnostics: weak signal or lost frames show up as stalled uploads (see known issue 23 of esp32_https_server)
    static void appendWifiInfo() {
        append("\n\n=== WiFi info ===\n");
        const wifi_mode_t mode = WiFi.getMode();
        if (mode == WIFI_MODE_AP || mode == WIFI_MODE_APSTA)
            append("Access point:          \t%u station(s), channel %u\n", (unsigned)WiFi.softAPgetStationNum(), (unsigned)WiFi.channel());
        if (mode == WIFI_MODE_STA || mode == WIFI_MODE_APSTA) {
            if (WiFi.status() == WL_CONNECTED)
                append("Station:               \tconnected, channel %u\n"
                       "RSSI:                  \t%d dBm\n",
                       (unsigned)WiFi.channel(), (int)WiFi.RSSI());
            else
                append("Station:               \tnot connected\n");
        }
        if (mode == WIFI_MODE_NULL)
            append("WiFi is off\n");
        else {
            // wifi_power_t is in 0.25 dBm units
            const int power = (int)WiFi.getTxPower();
            const int magnitude = power < 0 ? -power : power;
            // getSleep() returns wifi_ps_type_t: WIFI_PS_NONE (0), WIFI_PS_MIN_MODEM (1), WIFI_PS_MAX_MODEM (2)
            const int powerSave = (int)WiFi.getSleep();
            append(
                "Max TX power:          \t%s%d.%02d dBm\n"
                "Power save:            \t%s\n",
                power < 0 ? "-" : "", magnitude / 4, (magnitude % 4) * 25,
                powerSave == 0 ? "off" : (powerSave == 1 ? "min modem" : "max modem"));
        }
    }


    void sendStatistics(HTTPRequest* req, HTTPResponse* res) {
        size = 0;

        statistics::sample(false);
        const std::uint64_t total_run_time = statistics::totalRunTime();
        const std::uint64_t window_run_time = statistics::lastWindowTotalRunTime();

        append("=== Tasks info ===\n");
        const unsigned header_start = size;
        append("%-16s | %20s | %6s | %6s | %10s | %10s\n", "Name", "Ticks", "CPU %", "Last %", "Free stack", "Stack ptr");
        appendTableSeparator(header_start);

        statistics::sortTasks();
        const auto& tasks = statistics::tasks();
        for (std::size_t i = 0; i < statistics::taskCount(); i++) {
            const statistics::TaskEntry& t = tasks[i];
            char ticks_str[21];
            char total_percent_str[16];
            char window_percent_str[16];
            append(
                "%-16s | %20s | %6s | %6s | %10lu | %p\n",
                t.name,
                u64ToString(t.runTime, ticks_str),
                percent(t.runTime, total_run_time, total_percent_str),
                percent(t.lastWindowRunTime, window_run_time, window_percent_str),
                (unsigned long)t.minFreeStack,
                t.stackBase);
        }

        unsigned window_ms = (unsigned)(statistics::lastWindowDurationUs() / 1000);
        append("\nCPU %%  - since boot\nLast %% - in the last %u.%u s\n", window_ms / 1000, (window_ms % 1000) / 100);

        if (statistics::tooManyTasks())
            append("\n[Too many tasks - statistics not updated, increase statistics::max_tasks]\n");

        appendOutputsInfo();
        appendTemperatureInfo();

        multi_heap_info_t info;
        heap_caps_get_info(&info, MALLOC_CAP_8BIT);
        unsigned total_size = info.total_free_bytes + info.total_allocated_bytes;
        append(
            "\n\n=== Heap info ===\n"
            "Total size:            \t%6u\n"
            "Minimum free heap:     \t%6u\t( %2u%% )\n"
            "Total free bytes:      \t%6u\t( %2u%% )\n"
            "Total allocated bytes: \t%6u\t( %2u%% )\n"
            "Largest free block:    \t%6u\t( %2u%% )\n"
            "Blocks free:           \t%6u\n"
            "Blocks allocated:      \t%6u\n",
            total_size,
            info.minimum_free_bytes,
            info.minimum_free_bytes * 100 / total_size,
            info.total_free_bytes,
            info.total_free_bytes * 100 / total_size,
            info.total_allocated_bytes,
            info.total_allocated_bytes * 100 / total_size,
            info.largest_free_block,
            info.largest_free_block * 100 / total_size,
            info.free_blocks,
            info.allocated_blocks);

        appendWifiInfo();

        char size_str[24];
        res->setHeader("Content-Type", "text/plain");
        res->setHeader("Content-Length", itoa(size, size_str, 10));
        res->setHeader("Content-Disposition", "inline");
        res->write((uint8_t*)buf, size);
    }

}
