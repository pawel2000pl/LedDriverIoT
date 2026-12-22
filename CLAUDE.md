# IoT LED Driver — notes for Claude

> **Branch `no_multiplexer`:** contains the new analog input reading (section *Hardware → Analog inputs*). The work on it is **postponed** (December 2026); the development continues on `master`, whose code and notes are newer in other areas.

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

The binary is uploaded via the web panel: *Configuration → Update* (`POST /update`, OTA). App partition limit: **0x1E0000 = 1 966 080 B** (IDF 6.1.1 build: ~1.51 MB ≈ 77% since the resources are gzip-compressed; ~1.62 MB before).

## Layout

```
main/main.cpp            setup()/loop(): init order, configuration reset (reset pin held 10 s), rare checks every 15 s
main/src/                modules (each in its own namespace)
main/src/endpoints/      HTTP handlers; ALL routes are registered in endpoints/initialization.cpp
main/src/hardware_configurations/  board variants (simple1/2, multiplexer1/2/3, unconnected) + list.cpp
main/src/lib/            vendored libraries (ArduinoJson v7 single-header, esp32_https_server [meshtastic fork, patched locally: bug fixes + Mbed TLS 4/PSA port],
                         fixedpoint [pawel2000pl/fixed_point], littlefs) — do not modify unless necessary
resources/               front-end (HTML/JS/CSS/JSON) → compiled into main/src/resources.{h,cpp} (generated, git-ignored)
compilation_utils/       compile_resources.py, validate_json.py (port of the C++ validator), validate_config.cpp, validate_json_cases.{json,cpp,js} (C++ vs JS validator), quick_check.sh, index.html (container page)
doc/                     images for the Readme, pinout, KiCad board (doc/example_board)
build/, managed_components/, .cache/   build artifacts — do not read or edit
```

## Data flow (color)

```
knobs (thread, 20 ms) ──────────┐
web /color.json, /simple.html ──┼─> inputs::set{RGBW,HSVW,HSLW,Auto}  (color space conversion only, linear)
favorites ──────────────────────┘        │  internal state is always HSV + W (base color)
                                         v
animations (thread, 8 ms) ──> outputs::setDistortion() + outputs::writeOutput()  hsv→rgb, output filters, scaling, fade-out,
                                         │  gateLoadingTime, phases (phaseMode), transistor mapping
                                         v
                    ledc::setChannel()  LEDC low-speed, timer 0, 11 bit, freq 1–32 kHz
```

- `inputs::source_control` ∈ {scNone, scKnobs, scWeb, scFadingOut} — who controlled the color last.
- Input filters were removed in December 2026: inputs are linear, all curve correction is done by the output filters (`filters.globalOutputFilters`, `filters.outputFilters`). Old configurations may still contain `filters.inputFilters` / `filters.globalInputFilters` — they are ignored (no migration; dropped on the next save from the UI).
- Animations (thread, 8 ms) work through the *distortion* in `outputs` (hue_offset / scales), not by overwriting the color. **An animation is always running**: when no animation is selected, the builtin one (`builtin_stage` in `animations.cpp`: hue 0, S/V/W 1, small randomness) runs; with randomness 0 its distortion is exactly `{0,1,1,1}`. "Stop" = builtin animation with randomness scale 0.
- **Only the animation thread writes the output** (`writeOutput()` every 8 ms). Other modules just change the base color / fade-out scaling and do not call `writeOutput()`. The exception is `outputs::updateConfiguration()` (also used at boot, before the threads start).
- Animation modifiers (`animations::Scaling`: `speed` 0.1–5, `transitionBalance` −1..1, `colorRandomness[4]` 0–5) apply immediately: the transition keeps its progress as a part of the current phase (`fixed64_p`, 40 fraction bits) growing with the scaled speed, and unscaled random offsets. `transitionBalance` < 0 moves that part of the fade-in to the duration, > 0 that part of the duration to the fade-in (the sum stays). Starting a JSON animation resets them to the defaults (1 / 0 / 1). Endpoint `/animation_scaling.json` (GET/POST, partial POST allowed); defaults at boot from `channels.defaultAnimationScaling`, applied independently of `defaultColorEnabled` (as is `defaultAnimation`).
- Starting/stopping an animation from another thread only fills a pending request (`std::atomic`), the animation thread applies it before its next tick — the transition and the distortion are never modified concurrently. Stopping bakes the distortion into the base color, except when the builtin animation is running (it would accumulate its random deviations).
- Time: use unsigned differences of `millis()` (wraps after 49.7 days) or `esp_timer_get_time()` for long periods (`timer_shutdown`).
- `timer_shutdown` (thread, 20 ms) — automatic fade-out; `resetTimer()` after every user action.
- `temperature` — thermistors + internal sensor; restart above 85 °C, fan on at 70 °C / off at 45 °C.

## Conventions and patterns

- **Module = namespace** with `updateConfiguration(const JsonVariantConst configuration)`. A new module with configuration must be added to `modules::updateModules()` (wrapped in `threads_mgr::setLock`).
- **Numbers**: fixed point from `lib/fixedpoint` — `fixed32_c` (int32, 16 fractional bits; colors 0..1), `fixed64_f` (int64, 24 bits; filters), `fixed64` (default int64). `ColorChannels = std::array<fixed32_c,4>`. The ArduinoJson converter for fixedpoint is in `json_utils.h` (`.as<fixed32_c>()`).
- `constrain.h` replaces the Arduino `constrain` macro with a template — use `constrain<T>(...)`.
- Numbers read from JSON into module variables are clamped to the schema range with `jsonConstrained<T>(value, lo, hi)` / `jsonFixed32(value, lo, hi)` (`json_utils.h`; NaN → lo), also after validation: the validator compares the value rounded to float. Selectors (potentiometer / transistor mapping) map invalid values to "off" (4).
- `inplace_vector<T,N>` instead of `std::vector` where the capacity is fixed (until C++26). Capacities: HTTP routes **48** (38 used; the limit can be raised), hardware configurations **16**.
- Threads: `threads_mgr::TaskThread` — FreeRTOS, **2048 B** stack, priority 1. Synchronization is mostly the `settingsInLock` flag; `std::mutex` is used in these places: `outputs` (normal vs direct writes), `knobs::statistics` and `hardware` (`inputsMutex` - one analog refresh at a time, multiplexer selection pins are shared; `buffersMutex` - the analog buffers; lock order `inputsMutex` → `buffersMutex`). Do not do heavy work in these threads. FreeRTOS is **preemptive** (`CONFIG_FREERTOS_HZ=1000`, time slicing between equal priorities, `loopTask` with the HTTP server is also priority 1) — a thread can be interrupted anywhere, so shared multi-field state must not be modified from two threads.
- `ledc::setChannel` does the full `ledc_channel_config()` only on the first call / pin or inversion change; otherwise only `ledc_set_duty_with_hpoint()` + `ledc_update_duty()`.
- Memory: ~155 KB free heap. The HTTPS server handles requests only when the largest free block is ≥ 32 KB (HTTP ≥ 4 KB). Large JSONs: `server::sendJson` / `readJson` switch to streaming on their own.
- Logging: `logs::logger.print*()` (1 KB ring buffer, visible at `/logs.txt`).

## Configuration (JSON)

- Stored on LittleFS: `/configuration.json`, `/favorites.json`, `/animations.json`, `/cert.key`, `/cert.pub`. Defaults in `resources/default_*.json`.
- Custom schema format in `resources/config.schema.json` (types: object/fields, array/item, integer/float with min/max, string with regexp/min_length/max_length, boolean; references by name, e.g. `"wifi-entry"`). The validator exists in **three** copies: `main/src/validate_json.cpp` (device + host), `resources/validate_json.js` (front-end) and `compilation_utils/validate_json.py` — a change in validation semantics must be made in all of them. `quick_check.sh` runs `compilation_utils/validate_json_cases.json` through all three copies and compares the JS and Python results with C++ (`validate_json_cases.{cpp,js,py}`; add a case for every change). Regexps in the schema are POSIX ERE (`regcomp`) matched on UTF-8 bytes; the JS copy converts bracket expressions (inside `[]` a backslash is a literal character in POSIX, `]` right after `[`/`[^` is literal), so keep the patterns simple. `wifi-ssid` = 1–32 bytes, any characters (what 802.11 and `WiFi.begin()`/`softAP()` accept).
- Validation of requests (`server::readJson` → `configuration::assertJson(json, name, defaults)`) does not parse the whole schema: `getConfigSchema(name)` reads only the fragments (top-level entries `"name":{...}`) the entry needs, joined as `{fragment,...}` by `SchemaFragmentsReader` (`schema_reader.h`, an ArduinoJson custom reader) straight from `resource_config_schema_json.data`. The table `schema_entries` (offset/length of each fragment, closure of the references computed by `schema_entry_references()` in `validate_json.py`) is generated by `compile_resources.py`, which minifies `config.schema.json` member by member with `json.dumps` to know the offsets. `getConfigSchemaSize(name)` is the heap reserve in `readJson`. `validate_json_cases.cpp` (with `resources.cpp`) checks every sub-schema and compares validation with it and with the whole schema. Measured on the device (December 2026): the whole schema cost 8–9 ms and ~8.2 KB of heap per request; with the fragments `animation-scaling` 0.7 ms / 0.7 KB, `animations-list` 1.3 ms / 1.5 KB, `main` 5.8 ms / 6.2 KB.
- Missing keys are filled from the defaults (`defaults` in `validateJson`); `configuration::prepareConfiguration()` does this at boot and saves the upgraded file, so older configurations keep working after new fields are added. Unknown keys are kept, not rejected.
- **Renamed keys** need a migration, otherwise the user's value is silently replaced by the default. Existing migrations: `configuration::migrateLegacyKeys()` (device, at boot) and `migrateLegacyKeys()` in `resources/config.js` (import of an exported file). Both rename `hardware.potentionemterConfiguration` → `potentiometerConfiguration` and `hardware.scalling` → `scaling`. Further migrations, also in both places (device: `prepareConfiguration()`, front-end: `migrateConfiguration()` in `config.js`, which runs **before** the validation of an imported file): a configuration without `setup` gets `setup.pending = false` (an existing device is already configured), `hardware.gateLoadingTime` above the schema maximum (lowered 32 → 10 µs) is clamped, and a `wifi.hostname` that does not match `hostname-string` (the pattern accepted a backslash before December 2026) is replaced with the default one (device: `fixInvalidHostname()`; front-end: the key is deleted, the defaults fill it in). `POST /config.json` also treats a missing `setup` as `false`.
- **Adding a configuration field** = `default_config.json` + `config.schema.json` + reading it in the module's `updateConfiguration` + UI in `resources/config.html`/`config.js`/`config_components.js`. Then `quick_check.sh`.
- Output filters: arrays of 9 weights of mixed functions (`filter_functions.cpp`): x, x², √x, exp, asin, cos, 1-(1-x)², 1-√(1-x), sym-exp; the result is normalized to 0..1 and approximated by a polynomial.
- Version: `resources/version.json`.
- `setup.pending` (default **true** in `default_config.json`, so a fresh/reset/invalid configuration starts the wizard): the main page redirects to `/setup.html` unless the wizard was skipped in this tab within the last hour (`sessionStorage`, `setupWizardSkipped()` in `utils.js`). Config page: checkbox "Run the setup wizard"; "Default" also sets it.

## Performance of the web server (important for every front-end change)

- Responses are slow: a single request can take **seconds** (about 3 s was observed), especially over HTTPS when the keep-alive connection has expired and a new TLS handshake is needed. HTTP is noticeably faster.
- The server runs in the loop task and handles the connections one after another. Many requests sent at once do not make anything faster: they queue up, may time out, and their **responses can arrive out of order** (on the main page this made the colors jump randomly; in the setup wizard it made the knob bars jump).
- Rules for the front-end:
  - at most one request of a kind in flight; send the next one only after the previous one has finished (`updateFunction` with the `modified`/`ready` flags in `main.js`; `outputChain` and `startKnobPolling()` in `setup.js`). Never fire a `fetch` from a bare `setInterval` without such a guard;
  - refreshing GET requests triggered by events (`pageshow`, `visibilitychange`, ...) go through `singleFlight(fn, 1000)` from `utils.js`: at most one in flight and at most one start per second, other calls get the previous promise (`fetchVersionInfo`, `fetchMainPageState`);
  - `pageshow` also fires on the first load — react only to `event.persisted` (back/forward cache);
  - prefer one combined request over several: the main page loads everything with `GET /main_page.json` (color, animation modifiers, `resources_sha`) after the configuration; `onMainPageState()` listeners in `main.js` apply it and skip values the user is just changing;
  - send only the latest state - drop intermediate states instead of queueing all of them;
  - load data at page start sequentially when it is not needed immediately;
  - keep-alive / polling requests only when nothing else has been sent recently;
  - when the user answers a question about the device state (e.g. "is the LED strip lit now?"), keep the controls disabled until the device has confirmed that state (`lockButtonsUntil()` in `setup.js`; disabled buttons have `opacity: 50%`).

## Front-end (`resources/`)

- **Flat directory** — `compile_resources.py` does not support subdirectories. A file is served at `/<name>`; the C variable is the name with `.`→`_` (e.g. `resource_config_js`), so the file name must be a valid C identifier after that substitution.
- Minification is primitive (regex: removes `/* */`, removes `//...` up to the end of the line if there are no quotes, collapses whitespace). **Do not rely on ASI** — always use semicolons in JS; beware of `//` in strings/URLs.
- A `//` comment containing a quote is NOT removed by the minifier and swallows the rest of the file after whitespace collapsing — use `/* */` for such comments. Check: minify with the same regexes and run `node --check`.
- **Compression**: `compile_resources.py` gzips (level 9, `mtime=0` for reproducible output) every resource that is not `.json`, has no `template` in its name, and gets smaller (so `text_security.woff2` stays raw). `struct Resource` has `compressed`; compressed resources export `<name>_gzdata` / `<name>_gzsize` instead of `<name>_data` / `<name>_size`, so C++ code reading their bytes fails to compile. **Resources read by the C++ code (JSON parsed on the device, `sprintf` templates) must stay uncompressed** (`assert(!compressed)` in `configuration::getResourceJson` / `getReadStream`). `server::sendResourceData(req, res, resource, status)` adds `Content-Encoding: gzip`; if the client's `Accept-Encoding` excludes gzip (`server::acceptsGzip`: missing/empty header = acceptable, `q=0` honoured, `*` counts) a compressed resource gets **406**. ETags stay the SHA1 of the original file. Whole front-end ~202 KB minified → ~74 KB.
- Shared range-slider look: `raw-color-picker input[type=range]` and `.like-color-picker input[type=range]`. Animation modifier sliders: `animation_scaling.js` (main page below the knobs, configuration page). Main page: a small scroll in either direction finishes the move between the knobs and the modifiers (`main.js`, `scrollend`; CSS scroll snapping returned to the nearest position).
- Knob size (`knobPanels.js` `defaultResizeFunction`): the largest size at which all visible knobs fit the width of `#color-knob` and the viewport height below it (the white knob is always in its own row); `#color-knob` has `min-height`, so it can never overlap the content below.
- Cache: ETag = SHA1 of the original file (`utils.js`: of its final content), `Cache-Control` 5–7 days (random per response, so files expire separately).
- Version check (`checkResourcesVersion()` in `utils.js`, async): `compile_resources.py` fills in `utils.js` `CLIENT_RESOURCES_SHA` (= `RESOURCES_SHA1`) and `CLIENT_RESOURCE_ETAGS` (JSON `{"/name": etag without quotes}` of all other resources; utils.js grows by ~2 KB and changes whenever any resource changes). (1) `CLIENT_RESOURCES_SHA` != device SHA -> the running code is outdated; (2) otherwise `fetch(name, {cache: 'only-if-cached', mode: 'same-origin'})` of every resource (browser cache only, no requests to the device) and compare the `ETag` header: different -> outdated, not cached -> OK (downloaded when needed), `ETag` null -> OK (local override in DevTools - also a source `utils.js` override keeps the placeholders, so its checks are skipped). Outdated -> `/invalidate_cache`; still outdated afterwards (page from the back/forward cache) -> `location.reload()`; then only `console.warn`. `sessionStorage` guards (`invalidatedForVersion`, `reloadedForVersion`) - one attempt of each per version per tab. Device SHA: main page from `/main_page.json`, other pages `initUpdateChecker()` (`/version_info.json`): animations, config, favorites (after the initial requests), setup wizard (`initUpdateChecker(false)` once after `init()`, no listeners).
- `/invalidate_cache` (server-rendered, knows the current ETags of all resources): the same `only-if-cached` check, then downloads only the outdated files with `{cache: 'no-cache'}` (progress bar), then `location.replace(document.referrer)` (or `/`). `?all=1` (link on the config page) - all files revalidated (unchanged = 304). No `Clear-Site-Data`.
- JSON validation in the browser: `validate_json.js` - `assertJson(data, schemaName, defaults)` returns `{status: 'ok', data}` (a copy with the defaults filled in) or `{status: 'error', message}` (the device messages); `uploadJsonData(schemaName, defaults)` in `utils.js` uses it. Pages that validate (config, animations, setup) include `validate_json.js` and download `/config.schema.json` right after the requests needed to show the page: config page after `/config.json` + the animation names, animations page after the configuration + animations (then the version check), setup wizard after the first step is rendered, queued in `outputChain`. `prefetchJsonSchema(after)` / `loadJsonSchema()` share one cached promise per page; `assertJson()` waits for it, a failed download is started again. There is no validation endpoint (`/assert_json` was removed); the device still validates every POST.
- No-JS version ("bricks"): `/simple.html` rendered with `sprintf` from `simple_template.html` (`%s`/`%d` placeholders — order matters).

## Setup wizard (`resources/setup.html`, `setup.js`)

- The whole logic is in the front-end; the configuration is saved only at the end (`POST /config.json` with `setup.pending=false`, then `/restart`). "Exit wizard" posts the unchanged original configuration.
- Direct output mode: `outputs::setDirectMode(true)` + `outputs::writeDirect(duty[4], invert, frequency)` (raw LEDC duty 0..2047 per *physical* output, no filters/scaling/gate time/phases/mapping). `writeOutput()` returns immediately in the direct mode. `outputs::updateConfiguration()` always ends the direct mode.
- After "Save and restart" the page looks for the driver at `<protocol>//<hostname>.local/` (`probeNewAddress()`: `fetch` with `mode: 'no-cors'` - the server sends no CORS headers, an opaque response means the address works) and then shows "Open the main page". Over HTTPS the self-signed certificate of the new address usually makes the probe fail.
- Session: every `/setup/*` request carries a token (`setup_wizard::acquire`); another token gets HTTP 409 while the direct mode is on. Watchdog (`setup_wizard::checkWatchdog()` in `loop()`): 90 s without a request -> the saved configuration is passed to `outputs::updateConfiguration()`.
- Knobs: the knobs thread collects raw readings (`knobs::getRawStatistics`: last/min/max/mean/deviation); the wizard identifies a knob by the largest change between the left and right position. `hardware.invertKnobs[4]` (per potentiometer, applied after the bias).
- Saving a configuration does not reset the auto-shutdown timer when the light is already fading out / faded out (`timer_shutdown::updateConfiguration`).

## HTTP endpoints (endpoints/initialization.cpp)

GET: `/` (redirect to /index.html), `/logs.txt`, `/statistics.txt`, `/config.json`, `/favicon.ico`, `/networks.json`, `/refresh_networks`, `/open_access_point`, `/reconnect`, `/color.json[?colorspace=]`, `/main_page.json` (`{color: [4] in the web color space, animationScaling, resources_sha}`, `endpoints/main_page.cpp`), `/simple.html`, `/restart`, `/version_info.json`, `/favorite_color.html?code=`, `/get_favorites`, `/new_favorite?white=`, `/apply_favorite?code=`, `/invalidate_cache`, `/delete_cert`, `/get_temp`, `/get_tailored_scaling`, `/animations.json`, `/stop_animation` (builtin animation, randomness 0), `/default_animation` (builtin animation, modifiers 1), `/animation_scaling.json`, `/setup/knobs?token=[&reset=1]` (raw knob statistics, wizard keep-alive)
POST: `/config.json` (schema `main`), `/connect_to` (`wifi-entry`), `/color.json` (`color-channels`; missing channels keep the current values, responds with the color like GET), `/simple.html` (form ch0..ch3, 0–15), `/update` (OTA), `/save_favorites` (`favorites-list`), `/animations.json` (`animations-list`), `/start_animation` (`animation-start`), `/test_animation` (`animation-sequence`), `/animation_scaling.json` (`animation-scaling`), `/setup/output` (`setup-output`: token, duty[4], invert, frequency)
All other paths → static resources (`server::sendResource`), 404 or 302 (captive portal in AP mode), 406 for a compressed resource when the client does not accept gzip.

## Hardware

- Detected automatically at boot (`hardware::detectHardware`) by pin tests (pull-up/pull-down, shorts). Exactly one configuration should match; otherwise an error is logged and the first match is used.
- New board variant: a file in `hardware_configurations/` + an entry in `list.cpp`; the pin table in `Readme.md` and `doc/pinout-usage.ods`.
- **Analog inputs** (December 2026; potentiometers and thermistors are always read all at once):
  - `HardwareConfiguration::analogSteps` - `AnalogReadStep`s: set the selection pins (`hz_pins`/`low_pins`/`high_pins`), wait `relaxationDelay()` (≥ `RELAXATION_DELAY_US` = 1 ms, up to one tick more), read every pin of `read_pins` (average of `ANALOG_SAMPLES` = 5, scaled to 0..1). Every read pin of every step is one **raw channel**, numbered in order (steps, then pins). simple1/2: one step `read_pins = {2, 3, 4}`; multiplexers: one step per input, `read_pins = {2}`. Capacities: 8 steps, 4 read pins per step, 16 channels.
  - Per-configuration function pointers (defaults in brackets): `detect` (`detectEveryChannel` - `analogHasPotentiometer()` on every channel at boot; `assumeAllChannels` for hardware where that test makes no sense) fills `analogAvailable`; `aggregate` (`aggregateDirect` - copies the channels selected by `directPotentiometers` / `directThermistors`, `NO_ANALOG_CHANNEL` = none) turns the raw channels into the common format `AnalogReadings` (4 potentiometers + 4 thermistors, 0..1, enabled flags); `analogCode` (`analogCodeDirect`; alternative `analogCodeSteps`) is the middle part of `getCode()`.
  - Buffers: `hardware::refreshAnalogInputs()` reads all steps, aggregates and replaces the buffers; `getAnalogReadings()` returns a copy; `refreshAnalogInputsIfOlderThan(ms)`. The knobs thread refreshes in `knobs::check()` (only when `hasPotentiometers()`), `temperature::readTemperatures()` uses `refreshAnalogInputsIfOlderThan(THERMISTOR_READING_MAX_AGE)` (1 s; covers boot before the threads, `settingsInLock` and boards without potentiometers). `setup()` does the first refresh.
  - Hardware code (`/version_info.json` → `hardware`): `<name>@fFFrRR` + `analogCode` + `oOOOOOOOO`. `analogCodeDirect` = `pPPPPPPPPtTTTTTTTT` (read pin of every input, 00 = none/not detected; identical to the format before the change), `analogCodeSteps` = `sSScCCaAAAApPtT` (steps, channels, hex masks of available channels / enabled potentiometers / enabled thermistors). The front-end only displays it.
  - The multiplexer boards were not tested since the reads switch the multiplexer (TODO in `refreshLocked()`).
- LED outputs are inverted by default (`invertOutputs: true`), PWM 21800 Hz (lower frequencies made some power supplies whine), `gateLoadingTime` 0.55 µs (max 10 µs).
- First connection: AP `LedDriver` / password `ledDriver`, address `192.168.1.1`; mDNS `led-driver.local`. `/version_info.json` also returns `mac` (the wizard proposes `led-driver-xxxx`).

## How to work (for Claude)

- Files are accessed through the bridge to the user's computer (staging/commit). Verification in the cloud workspace is `quick_check.sh` (without `--idf`); the full build is `./compile_with_docker.sh` on the user's machine (~10 min, needs access to the docker socket - requires sudo, so the user runs it). Claude has no shell on the user's machine: the user runs `idf.py build`, Claude reads the logs from `build/log/` through the bridge.
- `quick_check.sh` does not compile the hardware code. For `hardware_configuration.cpp` + `hardware_configurations/*.cpp` a host build with a stub `Arduino.h` (pinMode/analogRead/micros/... and a `String` based on `std::string`) works with `g++ -std=gnu++2a` and allows comparing `getCode()` and the readings before/after a change.
- Quick IDF build: the user may run a watcher loop (code in `Readme.md`; it runs only while `idf.py` is on `PATH`):
  ```sh
  touch touch_to_compile
  while which idf.py
  do
      inotifywait -e modify,attrib,close_write touch_to_compile
      echo "Compilation started at $(date)" >> touch_to_compile
      python3 compilation_utils/compile_resources.py
      idf.py build 2>&1 | tee logs.txt
      echo "Compilation finished at $(date)" >> touch_to_compile
  done
  ```
  How to use it:
  1. Trigger: commit a new (unique, e.g. with a timestamp) content of `touch_to_compile`.
  2. After ~1–2 s stage `touch_to_compile` again. A `Compilation started at …` line appended below your content means the watcher is running. **No such line = the watcher is not running** — do not wait for the build; tell the user (in Polish) to start the loop, or ask them to run `idf.py build` manually.
  3. The build is done when `Compilation finished at …` appears (usually < 2 min). Then grep `logs.txt` (now written by the loop via `tee`; note that `compile_with_docker.sh` also writes `logs.txt`) or the newest `build/log/idf_py_stdout_output_*` / `idf_py_stderr_output_*`.
- Our own code (`main/`, including `main/src/lib/`) is expected to build **without warnings** on IDF 6.1.1 (cleaned up during the migration) — any warning from `main/` is new and matters. Warnings from ESP-IDF / `managed_components` headers are noise.
- ESP-IDF 6 treats default warnings as errors; `CONFIG_COMPILER_DISABLE_DEFAULT_ERRORS=y` is set in `sdkconfig` because arduino-esp32 and IDF headers do not compile otherwise. GCC 15 still makes `-Werror=overloaded-virtual` an error (use `using Base::method;` when adding an overload).
- ESP-IDF config structs (`ledc_*_config_t`, `temperature_sensor_config_t`, `esp_vfs_littlefs_conf_t`, ...): value-initialize with `= {}` and assign fields one by one. New fields in newer IDF versions are then zeroed, with no `-Wmissing-field-initializers` and no version `#if`s (this replaced the old `NEW_FLAGS` define).
- Mbed TLS 4 (IDF 6): no `ctr_drbg`/`entropy`/`rsa.h`/bignum in the public API, no RNG arguments — use PSA (`psa_generate_key`, `psa_generate_random`). The `esp32_https_server` port keeps the Mbed TLS 3 path under `#if MBEDTLS_VERSION_MAJOR >= 4` (`HTTPS_MBEDTLS_PSA`).
- Do not read whole: `main/src/resources.cpp` (~600 KB, generated), `lib/ArduinoJson/ArduinoJson.h`, `sdkconfig`, `logs*.txt` (grep instead of cat).
- After changes in `resources/` re-run `compile_resources.py`; after schema/configuration changes keep all validators in sync and run `quick_check.sh`.
