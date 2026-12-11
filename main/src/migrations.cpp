#include "migrations.h"
#include "configuration.h"
#include "logs.h"

namespace migrations {

    // Version of configurations saved before the versioning was introduced. The version is the date of the last change
    // of the configuration format (YYYYMMDD); the latest one is in default_config.json.
    constexpr int32_t FIRST_VERSION = 10000000;


    // Keys renamed after fixing typos; configurations saved by older firmware versions still use the old names.
    bool migrateLegacyKeys(JsonVariant configuration) {
        static const char* const renames[][2] = {
            {"potentionemterConfiguration", "potentiometerConfiguration"},
            {"scalling", "scaling"},
        };
        JsonObject hardwareJson = configuration["hardware"].as<JsonObject>();
        if (hardwareJson.isNull()) return false;
        bool changed = false;
        for (const auto& rename : renames) {
            if (hardwareJson[rename[0]].isNull()) continue;
            if (hardwareJson[rename[1]].isNull())
                hardwareJson[rename[1]] = hardwareJson[rename[0]];
            hardwareJson.remove(rename[0]);
            changed = true;
        }
        return changed;
    }


    // A configuration saved before the setup wizard existed has no "setup" entry. Such a device has already been
    // configured, so the wizard must not start on its own. Fresh configurations (no file, unreadable, invalid or after
    // a reset) are created from default_config.json, which has "pending": true.
    bool markExistingConfigurationAsSetUp(JsonVariant configuration) {
        if (!configuration["setup"]["pending"].isNull()) return false;
        configuration["setup"]["pending"] = false;
        return true;
    }


    // The maximum of hardware.gateLoadingTime was lowered (32 us -> 10 us). An older value above the new limit would make
    // the whole configuration invalid and replace it with the defaults (including Wi-Fi), so it is clamped instead.
    bool clampGateLoadingTime(JsonVariant configuration, const JsonVariantConst configSchema) {
        JsonVariant gateLoadingTime = configuration["hardware"]["gateLoadingTime"];
        const JsonVariantConst limit = configSchema["hardware-settings"]["fields"]["gateLoadingTime"]["max_value"];
        if (!gateLoadingTime.is<float>() || !limit.is<float>() || gateLoadingTime.as<float>() <= limit.as<float>())
            return false;
        configuration["hardware"]["gateLoadingTime"] = limit.as<float>();
        return true;
    }


    // The pattern of wifi.hostname was fixed (a backslash was accepted by mistake). A hostname that does not match it
    // would make the whole configuration invalid and replace it with the defaults (including Wi-Fi), so only the hostname
    // is replaced with the default one.
    bool fixInvalidHostname(JsonVariant configuration, const JsonVariantConst configSchema, const JsonVariantConst defaults) {
        JsonVariant hostname = configuration["wifi"]["hostname"];
        if (!hostname.is<const char*>() || validateJson(hostname, configSchema, configSchema["hostname-string"]).length() == 0)
            return false;
        logs::logger.printf("Invalid hostname replaced with the default one\n");
        configuration["wifi"]["hostname"] = defaults["wifi"]["hostname"];
        return true;
    }


    // A missing version means a configuration saved before the versioning. An invalid one (not an integer or below
    // FIRST_VERSION) means a damaged or hand-edited file - it is treated the same way (all migrations are applied, they
    // are safe to run again) instead of replacing the whole configuration (including Wi-Fi) with the defaults.
    int32_t getVersion(const JsonVariantConst configuration) {
        const JsonVariantConst version = configuration["version"];
        if (version.isNull())
            return FIRST_VERSION;
        if (!version.is<int32_t>() || version.as<int32_t>() < FIRST_VERSION) {
            logs::logger.printf("Invalid configuration version - all migrations applied\n");
            return FIRST_VERSION;
        }
        return version.as<int32_t>();
    }


    // Every block upgrades configurations saved with the given version or an older one. A new block goes at the end,
    // labelled with the latest version so far (the configurations it upgrades); then the version in default_config.json
    // is set to the date of the change (it is also the version the front-end writes). Migrations have to
    // be safe to run again: an invalid version runs all of them, and after a firmware downgrade (a version newer than
    // the latest one, all blocks skipped) the version is lowered, so the newer blocks run again after the next upgrade.
    // At the end the version is set to the latest one.
    bool migrate(JsonVariant configuration, const JsonVariantConst configSchema) {
        if (!configuration.is<JsonObject>())
            return false;
        const JsonDocument defaults = configuration::getDefaultConfiguration();
        const int32_t latestVersion = defaults["version"].as<int32_t>();
        const int32_t version = getVersion(configuration);
        bool changed = false;

        if (version <= 10000000) {
            // changed on the right of || - all migrations have to run
            changed = migrateLegacyKeys(configuration) || changed;
            changed = markExistingConfigurationAsSetUp(configuration) || changed;
            changed = clampGateLoadingTime(configuration, configSchema) || changed;
            changed = fixInvalidHostname(configuration, configSchema, defaults) || changed;
        }

        if (!configuration["version"].is<int32_t>() || configuration["version"].as<int32_t>() != latestVersion) {
            configuration["version"] = latestVersion;
            changed = true;
        }
        return changed;
    }


}

