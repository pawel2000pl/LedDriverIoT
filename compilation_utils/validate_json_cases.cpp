#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "../main/src/validate_json.h"
#include "../main/src/schema_reader.h"

// Runs the test cases (compilation_utils/validate_json_cases.json) through the C++ validator, the same code as on the device.
// Prints one JSON line per case: {"message": "...", "data": <the data after the validation (defaults filled in)>}.
// compilation_utils/validate_json_cases.{js,py} compare it with the other validators (see quick_check.sh).
// Also checks the sub-schemas read from the fragments of the generated resources (schema_reader.h, as on the device):
// every one must be readable, and validation with it must give the same result as with the whole schema.
//
// run from main project directory (after compile_resources.py):
// g++ -std=gnu++17 compilation_utils/validate_json_cases.cpp main/src/validate_json.cpp main/src/resources.cpp -o validate_json_cases
// ./validate_json_cases > cpp_results.jsonl

static bool readJsonFile(const std::string& filename, JsonDocument& document) {
    std::ifstream file(filename);
    if (!file) {
        fprintf(stderr, "Cannot open %s\n", filename.c_str());
        return false;
    }
    std::stringstream buffer;
    buffer << file.rdbuf();
    DeserializationError err = deserializeJson(document, buffer.str());
    if (err != DeserializationError::Ok) {
        fprintf(stderr, "Cannot parse %s: %s\n", filename.c_str(), err.c_str());
        return false;
    }
    return true;
}

int main() {
    JsonDocument schema;
    JsonDocument cases;
    if (!readJsonFile("resources/config.schema.json", schema)) return 1;
    if (!readJsonFile("compilation_utils/validate_json_cases.json", cases)) return 1;

    int result = 0;
    for (unsigned i = 0; i < schema_entries_count; i++) {
        const SchemaEntry& entry = schema_entries[i];
        JsonDocument subSchema;
        SchemaFragmentsReader reader((const char*)resource_config_schema_json.data, entry.fragments, entry.count);
        const DeserializationError err = deserializeJson(subSchema, reader);
        if (err != DeserializationError::Ok || subSchema[entry.name].isNull() || measureJson(subSchema) != entry.size) {
            fprintf(stderr, "Invalid sub-schema of %s: %s\n", entry.name, err.c_str());
            result = 1;
        }
    }

    for (JsonVariantConst testCase : cases.as<JsonArrayConst>()) {
        JsonDocument data;
        data.set(testCase["data"]);
        JsonDocument defaults;
        if (testCase["default_file"].is<const char*>()) {
            if (!readJsonFile(testCase["default_file"].as<std::string>(), defaults)) return 1;
        } else {
            defaults.set(testCase["default"]);
        }
        const std::string type = testCase["type"].as<std::string>();
        JsonDocument dataCopy;
        dataCopy.set(data);
        const std::string message = validateJson(data.as<JsonVariant>(), schema, schema[type], ".", defaults.as<JsonVariantConst>());

        const SchemaEntry* entry = findSchemaEntry(type.c_str());
        if (entry) {
            JsonDocument subSchema;
            SchemaFragmentsReader reader((const char*)resource_config_schema_json.data, entry->fragments, entry->count);
            deserializeJson(subSchema, reader);
            const std::string subMessage = validateJson(dataCopy.as<JsonVariant>(), subSchema, subSchema[type], ".", defaults.as<JsonVariantConst>());
            if (subMessage != message || dataCopy != data) {
                fprintf(stderr, "Sub-schema of %s gives a different result: \"%s\" instead of \"%s\"\n", type.c_str(), subMessage.c_str(), message.c_str());
                result = 1;
            }
        }

        JsonDocument result;
        result["message"] = message;
        result["data"] = data;
        std::string line;
        serializeJson(result, line);
        puts(line.c_str());
    }
    return result;
}
