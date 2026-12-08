#include "configuration.h"

#include <FS.h>
#include <SPIFFS.h>

#include "lib/littlefs/LittleFS.h"
#include "memory_stream.h"
#include "validate_json.h"
#include "schema_reader.h"
#include "hardware_configuration.h"
#include "logs.h"

#include <esp_mac.h>
#include <cassert>


namespace configuration {

    JsonDocument getResourceJson(const Resource& resource) {
        assert(!resource.compressed); // the device cannot decompress (see compile_resources.py)
        JsonDocument document;
        deserializeJson(document, resource.data);
        return document;
    }


    JsonDocument getDefaultConfiguration() {
        return getResourceJson(resource_default_config_json);
    }


    JsonDocument getDefaultFavorites() {
        return getResourceJson(resource_default_favorites_json);
    }


    JsonDocument getDefaultAnimations() {
        return getResourceJson(resource_default_animations_json);
    }


    JsonDocument getConfigSchema() {
        return getResourceJson(resource_config_schema_json);
    }


    JsonDocument getConfigSchema(const char* name) {
        const SchemaEntry* entry = findSchemaEntry(name);
        if (!entry) return getConfigSchema();
        assert(!resource_config_schema_json.compressed);
        JsonDocument document;
        SchemaFragmentsReader reader((const char*)resource_config_schema_json.data, entry->fragments, entry->count);
        deserializeJson(document, reader);
        return document;
    }


    unsigned getConfigSchemaSize(const char* name) {
        const SchemaEntry* entry = findSchemaEntry(name);
        return entry ? entry->size : resource_config_schema_json.size;
    }


    String assertJson(JsonVariant configuration, String name, const JsonVariantConst defaults) {
        // only the needed part of the schema (schema_reader.h)
        const auto configSchema = getConfigSchema(name.c_str());
        return validateJson(configuration, configSchema, configSchema[name], ".", defaults);
    }


    String assertConfiguration(JsonVariant configuration) {
        return assertJson(configuration, "main", getDefaultConfiguration());
    }


    JsonDocument getVersionInfo() {
        auto versionInfo = getResourceJson(resource_version_json);
        versionInfo["date"] = __DATE__;
        versionInfo["time"] = __TIME__;
        versionInfo["hardware"] = hardware::configuration->getCode();
        versionInfo["resources_sha"] = RESOURCES_SHA1;
        uint8_t mac[6] = {0};
        esp_read_mac(mac, ESP_MAC_WIFI_STA);
        char macString[18];
        snprintf(macString, sizeof(macString), "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        versionInfo["mac"] = macString;
        return versionInfo;
    }


    void removeFile(const String& filename) {
        LittleFS.remove(filename);
    }


    unsigned checkSum(const unsigned char* ptr, unsigned size, unsigned d) {
        unsigned long long int buf = 1;
        const unsigned char* endloop = ptr + size;
        for (auto i = ptr; i < endloop; i++) {
            buf = ((buf << 8) | *i);
            if (buf >> 56) buf %= d;
        }
        return (buf < d) ? buf % d : buf;
    }


    unsigned getFileBinLITTLEFS(const String& filename, std::vector<unsigned char>& buf) {
        File file = LittleFS.open(filename);
        if (file.available()) {
            buf.resize(file.size());
            file.readBytes((char*)buf.data(), file.size());
            file.close();
            return buf.size();
        }
        return 0;
    }


    unsigned getFileBinSPIFFS(const String& filename, std::vector<unsigned char>& buf) {
        File file = SPIFFS.open(filename);
        if (file.available()) {
            buf.resize(file.size());
            file.readBytes((char*)buf.data(), file.size());
            file.close();
            return buf.size();
        }
        return 0;
    }


    unsigned getFileBin(const String& filename, unsigned char* buf, unsigned max_size) {
        File file = LittleFS.open(filename);
        if (file.available()) {
            unsigned result = file.readBytes((char*)buf, std::min(max_size, file.size()));
            file.close();
            return result;
        }
        return 0;
    }


    void serializeToFile(const String filename, const JsonDocument& data) {
        std::size_t size = measureJson(data);
        std::vector<unsigned char> buf(size * 1.2f + 3);
        size = serializeJson(data, buf.data(), buf.size());
        saveFile(filename, buf.data(), size);
    }


    bool saveFile(const String& filename, const unsigned char* content, unsigned length) {
        const size_t CHUNK_SIZE = 256;
        const size_t TRIALS = 16;
        uint8_t verifyBuf[CHUNK_SIZE];

        logs::logger.printf("Saving file %s\n", filename.c_str());
        for (size_t attempt = 1; attempt <= TRIALS; ++attempt) {
            bool success = true;

            {
                File file = LittleFS.open(filename, FILE_WRITE);
                if (!file) {
                    logs::logger.printf("Attempt %u: open for write failed\n", attempt);
                    success = false;
                } else {
                    size_t writtenTotal = 0;
                    while (writtenTotal < length) {
                        size_t toWrite = min(CHUNK_SIZE, length - writtenTotal);
                        size_t written = file.write(content + writtenTotal, toWrite);
                        if (written != toWrite) {
                            logs::logger.printf("Attempt %u: write error at offset %u\n", attempt, writtenTotal);
                            success = false;
                            break;
                        }
                        writtenTotal += written;
                    }
                    file.close();
                }
            }

            if (success) {
                File file = LittleFS.open(filename, FILE_READ);
                if (!file) {
                    logs::logger.printf("Attempt %u: open for read failed\n", attempt);
                    success = false;
                } else {
                    size_t readTotal = 0;
                    while (readTotal < length) {
                        size_t toRead = min(CHUNK_SIZE, length - readTotal);
                        size_t readBytes = file.read(verifyBuf, toRead);
                        if (readBytes != toRead) {
                            logs::logger.printf("Attempt %u: read error at offset %u\n", attempt, readTotal);
                            success = false;
                            break;
                        }
                        if (memcmp(content + readTotal, verifyBuf, toRead) != 0) {
                            logs::logger.printf("Attempt %u: verify mismatch at offset %u\n", attempt, readTotal);
                            success = false;
                            break;
                        }
                        readTotal += readBytes;
                    }
                    file.close();
                }
            }

            if (success) {
                logs::logger.println("success");
                return true;
            }

            delay(5);
        }
        logs::logger.printf("Final failure after %u attempts: %s\n", TRIALS, filename.c_str());
        return false;
    }


    bool saveFile(const String& filename, const char* content) {
        unsigned length = -1;
        while (content[++length]);
        return saveFile(filename, (const unsigned char*)content, length);
    }


    bool saveFile(const String& filename, const String& content) {
        return saveFile(filename, (const unsigned char*)content.c_str(), content.length());
    }


    std::unique_ptr<Stream> getReadStream(const String& filename, const Resource* default_resource) {
        std::unique_ptr<Stream> file = std::make_unique<File>(LittleFS.open(filename, FILE_READ));
        if (file->available())
            return file;
        if (default_resource) {
            assert(!default_resource->compressed); // the device cannot decompress (see compile_resources.py)
            return std::make_unique<MemoryStream>(default_resource->data, default_resource->size);
        }
        return NULL;
    }


    std::unique_ptr<Stream> getConfigStream() {
        return getReadStream(CONFIGURATION_FILENAME, &resource_default_config_json);
    }


    JsonDocument getConfiguration() {
        JsonDocument configuration;
        auto stream = getConfigStream();
        DeserializationError err = deserializeJson(configuration, *stream);
        if (err != DeserializationError::Ok || assertConfiguration(configuration).length())
            configuration = getDefaultConfiguration();
        return configuration;
    }


    std::unique_ptr<Stream> getFavoritesStream() {
        return getReadStream(FAVORITES_FILENAME, &resource_default_favorites_json);
    }


    JsonDocument getFavorites() {
        JsonDocument favorites;
        auto stream = getFavoritesStream();
        DeserializationError err = deserializeJson(favorites, *stream);
        if (err != DeserializationError::Ok || assertJson(favorites, "favorites-list").length())
            favorites = getDefaultFavorites();
        return favorites;
    }


    std::unique_ptr<Stream> getAnimationsStream() {
        return getReadStream(ANIMATIONS_FILENAME, &resource_default_animations_json);
    }


    JsonDocument getAnimations() {
        JsonDocument animations;
        auto stream = getAnimationsStream();
        DeserializationError err = deserializeJson(animations, *stream);
        if (err != DeserializationError::Ok || assertJson(animations, "animations-list").length())
            animations = getDefaultAnimations();
        return animations;
    }


    void deleteCert() {
        removeFile(CERT_KEY_FILE_NAME);
        removeFile(CERT_PUB_FILE_NAME);
    }


    void rewriteFilesystem(bool fromSPIFFS=false) {
        logs::logger.println("Rewriting filesystem.");

        std::vector<String> filenames = {
            CONFIGURATION_FILENAME,
            FAVORITES_FILENAME,
            ANIMATIONS_FILENAME,
            CERT_KEY_FILE_NAME,
            CERT_PUB_FILE_NAME
        };

        const auto readFunction = fromSPIFFS ? getFileBinSPIFFS : getFileBinLITTLEFS;

        unsigned fileCount = filenames.size();
        std::vector<std::vector<unsigned char>> buffers;
        buffers.resize(fileCount);

        for (unsigned i=0;i<fileCount;i++) {
            delay(20);
            readFunction(filenames[i], buffers[i]);
        }

        delay(20);
        if (fromSPIFFS) {
            SPIFFS.end();
        } else {
            LittleFS.end();
        }
        delay(20);
        LittleFS.begin(true);
        delay(20);
        LittleFS.format();

        for (unsigned i=0;i<fileCount;i++) {
            delay(20);
            if (buffers[i].size())
                saveFile(filenames[i], buffers[i].data(), buffers[i].size());
        }
        delay(20);
    }


    void mountFileSystem() {
        bool success_read = false;
        bool many_trials = false;
        for (int i=0;i<16;i++) {
	        if (LittleFS.begin(false)) {
                success_read = true;
                break;
            }
            logs::logger.printf("LittleFS failed (%d/16)\n",i+1);
            many_trials = true;
            delay(100);
        }
        if (!success_read && SPIFFS.begin(false)) {
            logs::logger.println("SPIFFS succeeded.");
            rewriteFilesystem(true);
            logs::logger.println("Rewrote filesystem to LittleFS.");
        } else if (!success_read) {
            LittleFS.begin(true);
        } else if (many_trials) {
            rewriteFilesystem();
        }
    }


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
    bool fixInvalidHostname(JsonVariant configuration, const JsonVariantConst configSchema) {
        JsonVariant hostname = configuration["wifi"]["hostname"];
        if (!hostname.is<const char*>() || validateJson(hostname, configSchema, configSchema["hostname-string"]).length() == 0)
            return false;
        logs::logger.printf("Invalid hostname replaced with the default one\n");
        const JsonDocument defaults = getDefaultConfiguration();
        configuration["wifi"]["hostname"] = defaults["wifi"]["hostname"];
        return true;
    }


    void prepareConfiguration() {
        if (!LittleFS.exists(CONFIGURATION_FILENAME)) {
            // if no configuration - save default
            setConfiguration(getDefaultConfiguration());
            return;
        }

        JsonDocument configuration;
        if (deserializeJson(configuration, *getConfigStream()) != DeserializationError::Ok) {
            // if cannot read configuration as json - save default
            logs::logger.printf("Unreadable configuration - set to default\n");
            setConfiguration(getDefaultConfiguration());
            return;
        }

        const auto configSchema = getConfigSchema();
        // bitwise | on purpose - all migrations have to run
        const bool migrated = migrateLegacyKeys(configuration)
            | markExistingConfigurationAsSetUp(configuration)
            | clampGateLoadingTime(configuration, configSchema)
            | fixInvalidHostname(configuration, configSchema);
        if (!migrated && validateJson(configuration, configSchema, configSchema["main"], ".").length() == 0) {
            // configuration ok, no additional logs
            return;
        }

        if (validateJson(configuration, configSchema, configSchema["main"], ".", getDefaultConfiguration()).length() == 0 || migrated) {
            // configuration ok after upgrading - save the new one
            logs::logger.printf("Upgraded configuration\n");
            setConfiguration(configuration);
            return;
        }

        // invalid configuration and cannot be upgraded - save default
        logs::logger.printf("Invalid configuration - set to default\n");
        setConfiguration(getDefaultConfiguration());
    }


    void init() {
        mountFileSystem();
        prepareConfiguration();
    }


    void resetConfiguration() {
        LittleFS.format();
    }


    void setConfiguration(JsonDocument configuration) {
        serializeToFile(CONFIGURATION_FILENAME, configuration);
    }


    void setFavorites(JsonDocument favorites) {
        serializeToFile(FAVORITES_FILENAME, favorites);
    }


    void setAnimations(JsonDocument animations) {
        serializeToFile(ANIMATIONS_FILENAME, animations);
    }


}
