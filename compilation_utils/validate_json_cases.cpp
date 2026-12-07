#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "../main/src/validate_json.h"

// Runs the test cases (compilation_utils/validate_json_cases.json) through the C++ validator, the same code as on the device.
// Prints one JSON line per case: {"message": "...", "data": <the data after the validation (defaults filled in)>}.
// compilation_utils/validate_json_cases.js compares it with resources/validate_json.js (see quick_check.sh).
//
// run from main project directory:
// g++ -std=gnu++17 compilation_utils/validate_json_cases.cpp main/src/validate_json.cpp -o validate_json_cases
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

    for (JsonVariantConst testCase: cases.as<JsonArrayConst>()) {
        JsonDocument data;
        data.set(testCase["data"]);
        JsonDocument defaults;
        if (testCase["default_file"].is<const char*>()) {
            if (!readJsonFile(testCase["default_file"].as<std::string>(), defaults)) return 1;
        } else {
            defaults.set(testCase["default"]);
        }
        const std::string type = testCase["type"].as<std::string>();
        const std::string message = validateJson(data.as<JsonVariant>(), schema, schema[type], ".", defaults.as<JsonVariantConst>());
        JsonDocument result;
        result["message"] = message;
        result["data"] = data;
        std::string line;
        serializeJson(result, line);
        puts(line.c_str());
    }
    return 0;
}
