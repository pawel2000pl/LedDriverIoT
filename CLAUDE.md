# IoT LED Driver — notes for Claude

Driver for RGBW LED strips (4 PWM channels) on **ESP32-C3** (XIAO ESP32C3, Waveshare ESP32C3-Zero) with a web panel (HTTP:80 + HTTPS:443, self-signed), knobs (potentiometers), thermistors and a fan.
It builds in two ways: **ESP-IDF 6.1 + arduino-esp32 4.x as a component** (primary; migrated from IDF 5.5 / arduino-esp32 3.x in December 2026) and **Arduino IDE/CLI** (`main/main.ino` is an empty file for compatibility; the code lives in `main/main.cpp`).

## Language rules

- Chat with the user: **Polish**.
- Everything in the project — string literals, comments, documentation, UI texts, commit messages — **English**.
- Identifiers and code fragments are quoted exactly as they appear in the sources.

## Key commands

| Goal | Command |
|---|---|
| Fast check (seconds, no IDF) | `./compilation_utils/quick_check.sh` |
| As above + full IDF build | `./compilation_utils/quick_check.sh --idf` |
| Full build in Docker → `iot-led-driver.bin` | `./compile_with_docker.sh [IDF\|ARDUINO\|ALL]` — **takes ~10 minutes, run it sparingly** (once per finished change set, not after every edit). Log goes to `logs.txt`, the previous one to `logs.old`. |
| Generate resources (after EVERY change in `resources/`) | `python3 compilation_utils/compile_resources.py` |
| Local IDF build | `source ~/.espressif/tools/activate_idf_v6.1.1.sh && idf.py build` (first flash: `idf.py erase_flash`) — ESP-IDF 6.1.1 installed with EIM in `~/.espressif/v6.1.1`. Logs: `build/log/idf_py_stdout_output_*` (newest = highest mtime) |
| Validate JSON against the schema | `python3 compilation_utils/validate_json.py <file.json> resources/config.schema.json [type]` |

The binary is uploaded via the web panel: *Configuration → Update* (`POST /update`, OTA). App partition limit: **0x1E0000 = 1 966 080 B** (IDF 6.1.1 build: ~1.56 MB ≈ 79%).

## Layout

```
main/main.cpp            setup()/loop(): init order, configuration reset (reset pin held 10 s), rare checks every 15 s
main/src/                modules (each in its own namespace)
main/src/endpoints/      HTTP handlers; ALL routes are registered in endpoints/initialization.cpp
main/src/hardware_configurations/  board variants (simple1/2, multiplexer1/2/3, unconnected) + list.cpp
main/src/lib/            vendored libraries (ArduinoJson v7 single-header, esp32_https_server [meshtastic fork, patched locally: bug fixes + Mbed TLS 4/PSA port],
                         fixedpoint [pawel2000pl/fixed_point], littlefs) — do not modify unless necessary
resources/               front-end (HTML/JS/CSS/JSON) → compiled into main/src/resources.{h,cpp} (generated, git-ignored)
compilation_utils/       compile_resources.py, validate_json.py (port of the C++ validator), validate_config.cpp, quick_check.sh, index.html (container page)
doc/                     images for the Readme, pinout, KiCad board (doc/example_board)
build/, managed_components/, .cache/   build artifacts — do not read or edit
```

## Data flow (color)

```
knobs (thread, 20 ms) ──────────┐
web /color.json, /simple.html ──┼─> inputs::set{RGBW,HSVW,HSLW,Auto}  (input filters, color space)
favorites / animations ─────────┘        │  internal state is always HSV + W
                                         v
                    outputs::writeOutput()  hsv→rgb, output filters, scaling, fade-out,
                                         │  gateLoadingTime, phases (phaseMode), transistor mapping
                                         v
                    ledc::setChannel()  LEDC low-speed, timer 0, 11 bit, freq 1–32 kHz
```

- `inputs::source_control` ∈ {scNone, scKnobs, scWeb, scFadingOut} — who controlled the color last.
- Animations (thread, 8 ms) work through the *distortion* in `outputs` (hue_offset / scales), not by overwriting the color.
- `timer_shutdown` (thread, 20 ms) — automatic fade-out; `resetTimer()` after every user action.
- `temperature` — thermistors + internal sensor; restart above 85 °C, fan on at 70 °C / off at 45 °C.

## Conventions and patterns

- **Module = namespace** with `updateConfiguration(const JsonVariantConst configuration)`. A new module with configuration must be added to `modules::updateModules()` (wrapped in `threads_mgr::setLock`).
- **Numbers**: fixed point from `lib/fixedpoint` — `fixed32_c` (int32, 16 fractional bits; colors 0..1), `fixed64_f` (int64, 24 bits; filters), `fixed64` (default int64). `ColorChannels = std::array<fixed32_c,4>`. The ArduinoJson converter for fixedpoint is in `json_utils.h` (`.as<fixed32_c>()`).
- `constrain.h` replaces the Arduino `constrain` macro with a template — use `constrain<T>(...)`.
- `inplace_vector<T,N>` instead of `std::vector` where the capacity is fixed (until C++26). Capacities: HTTP routes **48** (about 35 used), hardware configurations **16**.
- Threads: `threads_mgr::TaskThread` — FreeRTOS, **2048 B** stack, priority 1. No mutexes; synchronization is the `settingsInLock` flag. Do not do heavy work in these threads.
- Memory: ~155 KB free heap. The HTTPS server handles requests only when the largest free block is ≥ 32 KB (HTTP ≥ 4 KB). Large JSONs: `server::sendJson` / `readJson` switch to streaming on their own.
- Logging: `logs::logger.print*()` (1 KB ring buffer, visible at `/logs.txt`).

## Configuration (JSON)

- Stored on LittleFS: `/configuration.json`, `/favorites.json`, `/animations.json`, `/cert.key`, `/cert.pub`. Defaults in `resources/default_*.json`.
- Custom schema format in `resources/config.schema.json` (types: object/fields, array/item, integer/float with min/max, string with regexp/min_length/max_length, boolean; references by name, e.g. `"wifi-entry"`). The validator exists in **two** copies: `main/src/validate_json.cpp` (device + host) and `compilation_utils/validate_json.py` — a change in validation semantics must be made in both.
- Missing keys are filled from the defaults (`defaults` in `validateJson`); `configuration::prepareConfiguration()` does this at boot and saves the upgraded file, so older configurations keep working after new fields are added. Unknown keys are kept, not rejected.
- **Renamed keys** need a migration, otherwise the user's value is silently replaced by the default. Existing migrations: `configuration::migrateLegacyKeys()` (device, at boot) and `migrateLegacyKeys()` in `resources/config.js` (import of an exported file). Both rename `hardware.potentionemterConfiguration` → `potentiometerConfiguration` and `hardware.scalling` → `scaling`.
- **Adding a configuration field** = `default_config.json` + `config.schema.json` + reading it in the module's `updateConfiguration` + UI in `resources/config.html`/`config.js`/`config_components.js`. Then `quick_check.sh`.
- Filters: arrays of 9 weights of mixed functions (`filter_functions.cpp`): x, x², √x, exp, asin, cos, 1-(1-x)², 1-√(1-x), sym-exp; the result is normalized to 0..1 and approximated by a polynomial.
- Version: `resources/version.json`.

## Front-end (`resources/`)

- **Flat directory** — `compile_resources.py` does not support subdirectories. A file is served at `/<name>`; the C variable is the name with `.`→`_` (e.g. `resource_config_js`), so the file name must be a valid C identifier after that substitution.
- Minification is primitive (regex: removes `/* */`, removes `//...` up to the end of the line if there are no quotes, collapses whitespace). **Do not rely on ASI** — always use semicolons in JS; beware of `//` in strings/URLs.
- Cache: ETag = SHA1 of the file, `Cache-Control` 5–7 days; `/invalidate_cache` forces a refresh.
- No-JS version ("bricks"): `/simple.html` rendered with `sprintf` from `simple_template.html` (`%s`/`%d` placeholders — order matters).

## HTTP endpoints (endpoints/initialization.cpp)

GET: `/` (redirect to /index.html), `/logs.txt`, `/statistics.txt`, `/config.json`, `/favicon.ico`, `/networks.json`, `/refresh_networks`, `/open_access_point`, `/reconnect`, `/color.json[?colorspace=]`, `/simple.html`, `/restart`, `/version_info.json`, `/favorite_color.html?code=`, `/get_favorites`, `/new_favorite?white=`, `/apply_favorite?code=`, `/invalidate_cache`, `/delete_cert`, `/get_temp`, `/get_tailored_scaling`, `/animations.json`, `/stop_animation`
POST: `/config.json` (schema `main`), `/assert_json` ({type,data,default}), `/connect_to` (`wifi-entry`), `/color.json` ([4 numbers]), `/simple.html` (form ch0..ch3, 0–15), `/update` (OTA), `/save_favorites` (`favorites-list`), `/animations.json` (`animations-list`), `/start_animation` (`animation-start`), `/test_animation` (`animation-sequence`)
All other paths → static resources (`server::sendResource`), 404 or 302 (captive portal in AP mode).

## Hardware

- Detected automatically at boot (`hardware::detectHardware`) by pin tests (pull-up/pull-down, shorts). Exactly one configuration should match; otherwise an error is logged and the first match is used.
- New board variant: a file in `hardware_configurations/` + an entry in `list.cpp`; the pin table in `Readme.md` and `doc/pinout-usage.ods`.
- LED outputs are inverted by default (`invertOutputs: true`), PWM 3800 Hz, `gateLoadingTime` 0.55 µs.
- First connection: AP `LedDriver` / password `ledDriver`, address `192.168.1.1`; mDNS `led-driver.local`.

## How to work (for Claude)

- Files are accessed through the bridge to the user's computer (staging/commit). Verification in the cloud workspace is `quick_check.sh` (without `--idf`); the full build is `./compile_with_docker.sh` on the user's machine (~10 min, needs access to the docker socket - requires sudo, so the user runs it). Claude has no shell on the user's machine: the user runs `idf.py build`, Claude reads the logs from `build/log/` through the bridge.
- Our own code (`main/`, including `main/src/lib/`) is expected to build **without warnings** on IDF 6.1.1 (cleaned up during the migration) — any warning from `main/` is new and matters. Warnings from ESP-IDF / `managed_components` headers are noise.
- ESP-IDF 6 treats default warnings as errors; `CONFIG_COMPILER_DISABLE_DEFAULT_ERRORS=y` is set in `sdkconfig` because arduino-esp32 and IDF headers do not compile otherwise. GCC 15 still makes `-Werror=overloaded-virtual` an error (use `using Base::method;` when adding an overload).
- ESP-IDF config structs (`ledc_*_config_t`, `temperature_sensor_config_t`, `esp_vfs_littlefs_conf_t`, ...): value-initialize with `= {}` and assign fields one by one. New fields in newer IDF versions are then zeroed, with no `-Wmissing-field-initializers` and no version `#if`s (this replaced the old `NEW_FLAGS` define).
- Mbed TLS 4 (IDF 6): no `ctr_drbg`/`entropy`/`rsa.h`/bignum in the public API, no RNG arguments — use PSA (`psa_generate_key`, `psa_generate_random`). The `esp32_https_server` port keeps the Mbed TLS 3 path under `#if MBEDTLS_VERSION_MAJOR >= 4` (`HTTPS_MBEDTLS_PSA`).
- Do not read whole: `main/src/resources.cpp` (~600 KB, generated), `lib/ArduinoJson/ArduinoJson.h`, `sdkconfig`, `logs*.txt` (grep instead of cat).
- After changes in `resources/` re-run `compile_resources.py`; after schema/configuration changes keep both validators in sync and run `quick_check.sh`.
