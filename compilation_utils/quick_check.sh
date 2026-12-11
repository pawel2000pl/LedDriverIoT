#!/bin/bash
# Fast host-side check of the project (no ESP-IDF / Docker needed), takes a few seconds.
# Idf.Dockerfile and Arduino.Dockerfile run it (with --strict) before the actual build; an error fails the image build.
#
# Usage (from any directory):
#   ./compilation_utils/quick_check.sh           # JSON validation + resources + C++ validator + C++/JS/Python validator comparison + JS syntax
#   ./compilation_utils/quick_check.sh --idf     # as above + idf.py build (requires an exported ESP-IDF)
#   ./compilation_utils/quick_check.sh --strict  # a missing node is an error instead of skipping the JS checks
# The options can be combined.

set -u
cd "$(dirname "$0")/.." || exit 1

RUN_IDF=0
STRICT=0
for arg in "$@"; do
    case "$arg" in
        --idf) RUN_IDF=1 ;;
        --strict) STRICT=1 ;;
        *) echo "Unknown argument: $arg"; echo "Usage: $0 [--idf] [--strict]"; exit 2 ;;
    esac
done

FAIL=0
step() { echo; echo "=== $1"; }
fail() { echo "!!! $1"; FAIL=1; }
node_missing() {
    if [ $STRICT -eq 1 ]; then
        fail "$1: node not found (required with --strict)"
    else
        echo "($1 skipped - node not found)"
    fi
}

step "Validating default JSON files against resources/config.schema.json"
python3 compilation_utils/validate_json.py resources/default_config.json resources/config.schema.json main \
    || fail "default_config.json"
python3 compilation_utils/validate_json.py resources/default_favorites.json resources/config.schema.json favorites-list \
    || fail "default_favorites.json"
python3 compilation_utils/validate_json.py resources/default_animations.json resources/config.schema.json animations-list \
    || fail "default_animations.json"

step "Checking that resources/ has no subdirectories (compile_resources.py does not support them)"
if [ -n "$(find resources -mindepth 1 -type d)" ]; then
    fail "subdirectories found in resources/: $(find resources -mindepth 1 -type d | tr '\n' ' ')"
else
    echo "OK"
fi

step "Compiling resources -> main/src/resources.{h,cpp}"
python3 compilation_utils/compile_resources.py | tail -5
[ "${PIPESTATUS[0]}" -eq 0 ] || fail "compile_resources.py"

step "C++ configuration validator (the same code as on the device: main/src/validate_json.cpp)"
TMP_BIN="$(mktemp /tmp/validate_configuration.XXXXXX)"
if g++ -std=gnu++17 compilation_utils/validate_config.cpp main/src/validate_json.cpp -o "$TMP_BIN"; then
    "$TMP_BIN" || fail "validate_configuration returned an error"
else
    fail "compilation of validate_config.cpp"
fi
rm -f "$TMP_BIN"

step "JS (resources/validate_json.js) and Python (compilation_utils/validate_json.py) validators give the same results as the C++ validator"
TMP_BIN="$(mktemp /tmp/validate_json_cases.XXXXXX)"
TMP_OUT="$(mktemp /tmp/validate_json_cases.XXXXXX)"
if g++ -std=gnu++17 compilation_utils/validate_json_cases.cpp main/src/validate_json.cpp main/src/resources.cpp -o "$TMP_BIN"; then
    if "$TMP_BIN" > "$TMP_OUT"; then
        python3 compilation_utils/validate_json_cases.py "$TMP_OUT" || fail "C++ and Python validators differ"
        if command -v node >/dev/null 2>&1; then
            node compilation_utils/validate_json_cases.js "$TMP_OUT" || fail "C++ and JS validators differ"
        else
            node_missing "C++ vs JS validator comparison"
        fi
    else
        fail "validate_json_cases returned an error (sub-schemas of the generated resources)"
    fi
else
    fail "compilation of validate_json_cases.cpp"
fi
rm -f "$TMP_BIN" "$TMP_OUT"

step "JS syntax"
if command -v node >/dev/null 2>&1; then
    for f in resources/*.js; do
        node --check "$f" 2>&1 || fail "syntax: $f"
    done
    echo "checked $(ls resources/*.js | wc -l) files"
else
    node_missing "JS syntax check"
fi

if [ $RUN_IDF -eq 1 ]; then
    step "idf.py build"
    if command -v idf.py >/dev/null 2>&1; then
        idf.py build 2>&1 | tail -20
        [ "${PIPESTATUS[0]}" -eq 0 ] || fail "idf.py build"
        if [ -f build/iot-led-driver.bin ]; then
            BIN=$(stat -c %s build/iot-led-driver.bin)
            echo "Binary size: $BIN B ($((BIN * 100 / 1966080))% of the 0x1E0000 app partition)"
        fi
    else
        fail "idf.py not found in PATH (run: . \$IDF_PATH/export.sh)"
    fi
fi

echo
if [ $FAIL -eq 0 ]; then echo "ALL OK"; else echo "ERRORS FOUND (see above)"; fi
exit $FAIL
