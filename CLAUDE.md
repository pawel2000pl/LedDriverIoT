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
| Fast check where a missing `node` is an error (both Dockerfiles run it before the build; any error fails the image build) | `./compilation_utils/quick_check.sh --strict` |
| Full build in Docker → `iot-led-driver.bin` | `./compile_with_docker.sh [IDF\|ARDUINO\|ALL]` — **takes ~10 minutes, run it sparingly** (once per finished change set, not after every edit). Log goes to `logs.txt`, the previous one to `logs.old`. Requires BuildKit (Buildx); the binary is copied via the `binaries` stage (`--output`), the default target `server` still serves the results on port 8000. |
| Generate resources (after EVERY change in `resources/`) | `python3 compilation_utils/compile_resources.py` |
| Local IDF build | `source ~/.espressif/tools/activate_idf_v6.1.1.sh && idf.py build` (first flash: `idf.py erase_flash`) — ESP-IDF 6.1.1 installed with EIM in `~/.espressif/v6.1.1`. Logs: `build/log/idf_py_stdout_output_*` (newest = highest mtime) |
| Validate JSON against the schema | `python3 compilation_utils/validate_json.py <file.json> resources/config.schema.json [type]` |

The binary is uploaded via the web panel: *Configuration → Update* (`POST /update`, OTA). App partition limit: **0x1E0000 = 1 966 080 B** (IDF 6.1.1 build: ~1.37 MB ≈ 70% with the gzip-compressed resources).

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
- Time: `millis()` and `micros()` are 32-bit on the ESP32-C3 (wrap after 49.7 days / **71.6 minutes**). Either keep the time in 32 bits (`unsigned long`/`std::uint32_t`) and compare only unsigned differences (`now - start < timeout`, never `now < start + timeout`), or use `millis64()`/`micros64()` from `time64.h` (`esp_timer_get_time()`, no wrap) for periods that can exceed 49.7 days and for 64-bit variables. Never store `millis()` in a 64-bit variable: the difference with a later `millis()` is huge after the wrap. A 64-bit variable shared between threads is not atomic on RV32 (two 32-bit words): guard it with a mutex (`timer_shutdown::FadeOutTimer`).
- On-time statistics (`/statistics.txt`): `writeOutput()` / `writeDirect()` add elapsed time × previous duty to 32-bit µs counters per *physical* output (`outputs`, guarded by `outputMutex`; the duty is the one returned by `ledc::setChannel*()`); `outputs::takeOnTimes()` reads and resets them atomically, `statistics::sample()` (every 15 s and before a report) sums them in 64 bits. Since boot only, not saved. "On" = PWM active, independent of `invertOutputs`.
- `timer_shutdown` (thread, 20 ms) — two instances of `FadeOutTimer` (countdown to `off_time`, the last `fade_out_time` before it is the fade-out); `checkTimer()` multiplies both scalings and is the only caller of `outputs::setFadeoutScaling()`:
  - `auto_shutdown` — emergency shutdown (`channels.autoShutdown`), restarted by `resetTimer()` after every user action;
  - `sleep_timer` — countdown started on the main page (`setSleepTimer(seconds)`, 0 = off; the time includes the fade-out and is not saved, only `channels.sleepTimer.fadeOutTime`, max 600 s, is in the configuration). `resetTimer()` turns it off only when it is already fading out or the light is off. Setting it also counts as a user action.
- `temperature` — thermistors + internal sensor; restart above 85 °C, fan on at 70 °C / off at 45 °C.

## Conventions and patterns

- **Module = namespace** with `updateConfiguration(const JsonVariantConst configuration)`. A new module with configuration must be added to `modules::updateModules()` (it runs under `threads_mgr::SettingsLock`).
- **Numbers**: fixed point from `lib/fixedpoint` — `fixed32_c` (int32, 16 fractional bits; colors 0..1), `fixed64_f` (int64, 24 bits; filters), `fixed64` (default int64). `ColorChannels = std::array<fixed32_c,4>`. The ArduinoJson converter for fixedpoint is in `json_utils.h` (`.as<fixed32_c>()`).
- `constrain.h` replaces the Arduino `constrain` macro with a template — use `constrain<T>(...)`.
- Numbers read from JSON into module variables are clamped to the schema range with `jsonConstrained<T>(value, lo, hi)` / `jsonFixed32(value, lo, hi)` (`json_utils.h`; NaN → lo), also after validation: the validator compares the value rounded to float. Selectors (potentiometer / transistor mapping) map invalid values to "off" (4).
- `inplace_vector<T,N>` instead of `std::vector` where the capacity is fixed (until C++26). Capacities: HTTP routes **48** (38 used; the limit can be raised), hardware configurations **16**.
- Threads: `threads_mgr::TaskThread` — FreeRTOS, **2048 B** stack, priority 1. A configuration update holds `threads_mgr::SettingsLock` (RAII): every `TaskThread` has its own mutex held while its handler runs, the lock takes all of them, so it waits for the running handlers (usually up to ~20 ms, the knobs thread sleeps while reading). One mutex per thread on purpose: a shared one would let the knobs thread delay the animations. It is not recursive, and `animations::startAnimation*()` / `stopAnimation()` must not be called under it (they wait for the animation thread). Lock order: thread mutexes → `outputMutex`. Other uses of `std::mutex`: `outputs` (normal vs direct writes, on-time counters), `knobs::statistics` and `hardware` (`inputsMutex` - one analog read at a time, multiplexer selection pins are shared). Do not do heavy work in these threads. FreeRTOS is **preemptive** (`CONFIG_FREERTOS_HZ=1000`, time slicing between equal priorities, `loopTask` with the HTTP server is also priority 1) — a thread can be interrupted anywhere, so shared multi-field state must not be modified from two threads.
- `ledc::setChannel` does the full `ledc_channel_config()` only on the first call / pin or inversion change; otherwise only `ledc_set_duty_with_hpoint()` + `ledc_update_duty()`.
- Memory: ~155 KB free heap. The HTTPS server handles requests only when the largest free block is ≥ 32 KB (HTTP ≥ 4 KB). Large JSONs: `server::sendJson` / `readJson` switch to streaming on their own.
- **Binary size: do not use C++ streams or `std::locale`** (`<sstream>`, `<iostream>`, `<iomanip>`, `<locale>`) in `main/`: a single use links all locale facets (removing them made the IDF build 167 KB smaller). Use `snprintf`, `strtol`, `String`, `std::string`. For the same reason the WebSocket part of `esp32_https_server` is compiled only with `HTTPS_ENABLE_WEBSOCKETS=1` (default 0).
- `main/build_opt.h` = extra compiler flags of the **Arduino** build only (sketch + core; IDF ignores it). It is passed to GCC as a response file: **flags only, no comments**. It turns off C++ exceptions, which the precompiled Arduino SDK enables (the unwind tables take over 100 KB); the IDF build has them disabled in `sdkconfig`. Flags in `compiler.cpp.extra_flags` cannot do that, because the SDK flags come after them. The rest of the size difference (newlib, assertion texts, wider lwIP / Mbed TLS configuration) is in the precompiled SDK libraries.
- Logging: `logs::logger.print*()` (1 KB ring buffer, visible at `/logs.txt`).

## Configuration (JSON)

- Stored on LittleFS: `/configuration.json`, `/favorites.json`, `/animations.json`, `/cert.key`, `/cert.pub`. Defaults in `resources/default_*.json`.
- Custom schema format in `resources/config.schema.json` (types: object/fields, array/item, integer/float with min/max, string with regexp/min_length/max_length, boolean; references by name, e.g. `"wifi-entry"`). The validator exists in **three** copies: `main/src/validate_json.cpp` (device + host), `resources/validate_json.js` (front-end) and `compilation_utils/validate_json.py` — a change in validation semantics must be made in all of them. `quick_check.sh` runs `compilation_utils/validate_json_cases.json` through all three copies and compares the JS and Python results with C++ (`validate_json_cases.{cpp,js,py}`; add a case for every change). Regexps in the schema are POSIX ERE (`regcomp`) matched on UTF-8 bytes; the JS copy converts bracket expressions (inside `[]` a backslash is a literal character in POSIX, `]` right after `[`/`[^` is literal), so keep the patterns simple. `wifi-ssid` = 1–32 bytes, any characters (what 802.11 and `WiFi.begin()`/`softAP()` accept).
- Validation of requests (`server::readJson` → `configuration::assertJson(json, name, defaults)`) does not parse the whole schema: `getConfigSchema(name)` reads only the fragments (top-level entries `"name":{...}`) the entry needs, joined as `{fragment,...}` by `SchemaFragmentsReader` (`schema_reader.h`, an ArduinoJson custom reader) straight from `resource_config_schema_json.data`. The table `schema_entries` (offset/length of each fragment, closure of the references computed by `schema_entry_references()` in `validate_json.py`) is generated by `compile_resources.py`, which minifies `config.schema.json` member by member with `json.dumps` to know the offsets. `getConfigSchemaSize(name)` is the heap reserve in `readJson`. `validate_json_cases.cpp` (with `resources.cpp`) checks every sub-schema and compares validation with it and with the whole schema. Measured on the device (December 2026): the whole schema cost 8–9 ms and ~8.2 KB of heap per request; with the fragments `animation-scaling` 0.7 ms / 0.7 KB, `animations-list` 1.3 ms / 1.5 KB, `main` 5.8 ms / 6.2 KB.
- Missing keys are filled from the defaults (`defaults` in `validateJson`); `configuration::prepareConfiguration()` does this at boot and saves the upgraded file, so older configurations keep working after new fields are added. Unknown keys are kept, not rejected.
- **Migrations** of older configurations exist in two copies with the same function names and logic: `main/src/migrations.cpp` (namespace `migrations`, called by `configuration::prepareConfiguration()` at boot) and the `migrations` object in `resources/config.js` (import of an exported file, runs **before** the validation; `POST /config.json` does not migrate). Each function returns `true` when it changed the configuration.
  - **Versioning**: top-level `version` (schema `config-version`, integer 10000000–99999999) = date of the last change of the configuration format (YYYYMMDD). The latest version is the one in `default_config.json` (the only source: both `migrate(configuration, configSchema, defaults)` read it from the defaults). `getVersion()`: a missing version, a non-integer or a value below 10000000 (`FIRST_VERSION`) counts as 10000000 (a configuration from before the versioning; an invalid value is logged). `migrate()` runs ascending blocks `if (version <= X) {...}` (no `switch`: any date between the blocks works) and finally sets `version` to the latest one (also lowers it after a firmware downgrade - all blocks skipped). The config page keeps the version in a disabled field (*Update* section, `#config-version`), so `dumpConfig()` (save, export, unsaved-changes check) carries it.
  - **A new migration**: a function in both copies, a block `if (version <= <current latest version>)` at the end of both `migrate()`, then the date of the change in `default_config.json`. Migrations must be safe to run again (an invalid version runs all of them, a downgrade + upgrade runs the newer ones again). A new field with a default value needs no migration (missing keys are filled from the defaults); bumping the version for it is optional.
  - **Renamed keys** need a migration, otherwise the user's value is silently replaced by the default. Existing migrations (block `version <= 10000000`): `migrateLegacyKeys` (`hardware.potentionemterConfiguration` → `potentiometerConfiguration`, `hardware.scalling` → `scaling`), `markExistingConfigurationAsSetUp` (a configuration without `setup.pending` gets `false` - an existing device is already configured), `clampGateLoadingTime` (`hardware.gateLoadingTime` above the schema maximum, lowered 32 → 10 µs, is clamped) and `fixInvalidHostname` (a `wifi.hostname` that does not match `hostname-string` - the pattern accepted a backslash before December 2026 - is replaced with the default one). `POST /config.json` fills missing keys from the defaults (a missing `setup` gets `pending: true`).
- **Adding a configuration field** = `default_config.json` + `config.schema.json` + reading it in the module's `updateConfiguration` + UI in `resources/config.html`/`config.js`/`config_components.js`. Then `quick_check.sh`.
- Output filters: arrays of 9 weights of mixed functions (`filter_functions.cpp`): x, x², √x, exp, asin, cos, 1-(1-x)², 1-√(1-x), sym-exp; the result is normalized to 0..1 and approximated by a polynomial.
- Version: `resources/version.json`.
- `setup.pending` (default **true** in `default_config.json`, so a fresh/reset/invalid configuration starts the wizard): the main page redirects to `/setup.html` unless the wizard was skipped in this tab within the last hour (`sessionStorage`, `setupWizardSkipped()` in `utils.js`). Config page: checkbox "Run the setup wizard"; "Default" also sets it.
- Loading the configuration in the pages (`config_fetcher.js`): `refreshConfig()` **never falls back to `/default_config.json`** (only the "Default" button downloads it, with `fetchConfigJson()`) - the pages come from the browser cache while the device is off, and the defaults would open the setup wizard or fill the config page with defaults that could be saved. At page start `configPromise` retries `/config.json` (2 s → 10 s, one request at a time) with a "device is not reachable" notice and never rejects; Save on the config page refuses to run before the configuration has been loaded.
- Interface locks (`setInterfaceLock(area, message)` / `withInterfaceLock(area, message, action)` / `fillAndUnlock(area, fill)` in `utils.js`, `.interface-lock` in `styles.css`): a blurred overlay with a message, the rest of the area is `inert`. Loading / Revert / checking an import block only a `.lock-area` element (`#config-area`, `#animations-area`, `#favorites-div`; the menu and Stop / Default animation still work, their `onclick` needs no script), and the overlay is already in the HTML. Saving, "Default" and the firmware update block `document.body` (with the menu, plus a `beforeunload` question). `trySaveJson()` resolves to an error message or `null`; the state "saved" (`config` in `saveConfig()`, `savedFavorites`) changes only after `null`. `fetchJson()` / `trySaveJson()` have a 30 s limit (`REQUEST_TIMEOUT_MS`), so a lock always ends; data needed at page start is retried with `loadUntilReachable()` instead, one request after another.

## Performance of the web server (important for every front-end change)

- Responses are slow: a single request can take **seconds** (about 3 s was observed), especially over HTTPS when the keep-alive connection has expired and a new TLS handshake is needed. HTTP is noticeably faster.
- The server runs in the loop task and handles the connections one after another. Many requests sent at once do not make anything faster: they queue up, may time out, and their **responses can arrive out of order** (on the main page this made the colors jump randomly; in the setup wizard it made the knob bars jump).
- Rules for the front-end:
  - at most one request of a kind in flight; send the next one only after the previous one has finished (`updateFunction` with the `modified`/`ready` flags in `main.js`; `outputChain` and `startKnobPolling()` in `setup.js`). Never fire a `fetch` from a bare `setInterval` without such a guard;
  - refreshing GET requests triggered by events (`pageshow`, `visibilitychange`, ...) go through `singleFlight(fn, 1000)` from `utils.js`: at most one in flight and at most one start per second, other calls get the previous promise (`fetchVersionInfo`, `fetchMainPageState`);
  - `pageshow` also fires on the first load — react only to `event.persisted` (back/forward cache);
  - prefer one combined request over several: the main page loads everything with `GET /main_page.json` (color, animation modifiers, sleep timer, `resources_sha`) after the configuration; `onMainPageState()` listeners in `main.js` apply it and skip values the user is just changing;
  - send only the latest state - drop intermediate states instead of queueing all of them;
  - load data at page start sequentially when it is not needed immediately;
  - keep-alive / polling requests only when nothing else has been sent recently;
  - when the user answers a question about the device state (e.g. "is the LED strip lit now?"), keep the controls disabled until the device has confirmed that state (`lockButtonsUntil()` in `setup.js`; disabled buttons have `opacity: 50%`).

## Front-end (`resources/`)

- **Flat directory** — `compile_resources.py` does not support subdirectories. A file is served at `/<name>`; the C variable is the name with `.`→`_` (e.g. `resource_config_js`), so the file name must be a valid C identifier after that substitution.
- Minification is primitive (regex: removes `/* */`, removes `//...` up to the end of the line if there are no quotes, collapses whitespace). **Do not rely on ASI** — always use semicolons in JS; beware of `//` in strings/URLs.
- A `//` comment containing a quote is NOT removed by the minifier and swallows the rest of the file after whitespace collapsing — use `/* */` for such comments. Check: minify with the same regexes and run `node --check`.
- **Compression**: `compile_resources.py` gzips (level 9, `mtime=0` for reproducible output) every resource that is not `.json`, has no `template` in its name, and gets smaller (so `text_security.woff2` stays raw). `struct Resource` has `compressed`; compressed resources export `<name>_gzdata` / `<name>_gzsize` instead of `<name>_data` / `<name>_size`, so C++ code reading their bytes fails to compile. **Resources read by the C++ code (JSON parsed on the device, `sprintf` templates) must stay uncompressed** (`assert(!compressed)` in `configuration::getResourceJson` / `getReadStream`). `server::sendResourceData(req, res, resource, status)` adds `Content-Encoding: gzip`; if the client's `Accept-Encoding` excludes gzip (`server::acceptsGzip`: missing/empty header = acceptable, `q=0` honoured, `*` counts) a compressed resource gets **406**. ETags stay the SHA1 of the original file. Whole front-end ~207 KB minified → ~75 KB.
- Shared range-slider look: `raw-color-picker input[type=range]` and `.like-color-picker input[type=range]`. Animation modifier sliders: `animation_scaling.js` (main page below the knobs, configuration page). Main page: a small scroll in either direction finishes the move between the knobs and the modifiers (`main.js`, `scrollend`; CSS scroll snapping returned to the nearest position).
- Sleep timer (`sleep_timer.js`, markup in `index.html`): round button in the upper right corner (radius = `knobRadius` of the virtual knobs, min. 22 px), a vertical slider with an exponential scale below it (integer positions: 0 = off, 1–48 = max(10 min, fade-out time) … 2 h) and a transparent backdrop closing it, all `position: absolute` above the knobs. The page counts down locally from the time in `/main_page.json`; the selected time is shown until the device confirms it. A color change during the fade-out turns the timer off on the device, so the page then reloads its state (`refreshSleepTimerAfterAction()` in `main.js`).
- Knob size (`knobPanels.js` `defaultResizeFunction`): the largest size at which all visible knobs fit the width of `#color-knob` and the viewport height below it (the white knob is always in its own row); `#color-knob` has `min-height`, so it can never overlap the content below.
- Cache: ETag = SHA1 of the file, `Cache-Control` 5–7 days; `/invalidate_cache` forces a refresh (each download up to 3 attempts, 30 s timeout; 404 is expected for `/not_found.html`; `?all=1` revalidates all files).
- Client app upgrade check (`checkResourcesVersion()` in `utils.js`): `utils.js` has the SHA of all resources and their ETags baked in by `compile_resources.py`; a different SHA from the device (`/version_info.json`, `/main_page.json`) or an outdated cached file -> `/invalidate_cache`, then a reload, then a `confirm` (OK -> `/invalidate_cache?all=1`, Cancel -> the outdated version is used). Each step at most once per 5 minutes (`CLIENT_UPGRADE_GUARD_MS`) and device version per tab (sessionStorage guards `"<sha> <time>"`), so a tab open for months retries later and nothing loops.
- JSON validation in the browser: `validate_json.js` - `assertJson(data, schemaName, defaults)` returns `{status: 'ok', data}` (a copy with the defaults filled in) or `{status: 'error', message}` (the device messages); `uploadJsonData(schemaName, defaults)` in `utils.js` uses it. Pages that validate (config, animations, setup) include `validate_json.js` and download `/config.schema.json` right after the requests needed to show the page: config page after `/config.json` + the animation names, animations page after the configuration + animations (then the version check), setup wizard after the first step is rendered, queued in `outputChain`. `prefetchJsonSchema(after)` / `loadJsonSchema()` share one cached promise per page; `assertJson()` waits for it, a failed download is started again. There is no validation endpoint (`/assert_json` was removed); the device still validates every POST.
- No-JS version ("bricks"): `/simple.html` rendered with `sprintf` from `simple_template.html` (`%s`/`%d` placeholders — order matters).

## Setup wizard (`resources/setup.html`, `setup.js`)

- The whole logic is in the front-end; the configuration is saved only at the end (`POST /config.json` with `setup.pending=false`, then `/restart`). "Exit wizard" posts the unchanged original configuration.
- Direct output mode: `outputs::setDirectMode(true)` + `outputs::writeDirect(duty[4], invert, frequency)` (raw LEDC duty 0..2047 per *physical* output, no filters/scaling/gate time/phases/mapping). `writeOutput()` returns immediately in the direct mode. `outputs::updateConfiguration()` always ends the direct mode.
- After "Save and restart" the page looks for the driver at `<protocol>//<hostname>.local/` (`probeNewAddress()`: `fetch` with `mode: 'no-cors'` - the server sends no CORS headers, an opaque response means the address works) and then shows "Open the main page". Over HTTPS the self-signed certificate of the new address usually makes the probe fail.
- Session: every `/setup/*` request carries a token (`setup_wizard::acquire`); another token gets HTTP 409 while the direct mode is on. Watchdog (`setup_wizard::checkWatchdog()` in `loop()`): 90 s without a request -> the saved configuration is passed to `outputs::updateConfiguration()`.
- Knobs: the knobs thread collects raw readings (`knobs::getRawStatistics`: last/min/max/mean/deviation); the wizard identifies a knob by the largest change between the left and right position. `hardware.invertKnobs[4]` (per potentiometer, applied after the bias).
- Saving a configuration does not reset the auto-shutdown timer when the light is already fading out / faded out, and never resets the sleep timer (`timer_shutdown::updateConfiguration`).

## HTTP endpoints (endpoints/initialization.cpp)

GET: `/` (redirect to /index.html), `/logs.txt`, `/statistics.txt` (tasks, uptime and on-time of the outputs, temperatures, heap, WiFi: RSSI, channel, TX power, power save), `/config.json`, `/favicon.ico`, `/networks.json`, `/refresh_networks`, `/open_access_point`, `/reconnect`, `/color.json[?colorspace=]`, `/main_page.json` (`{color: [4] in the web color space, animationScaling, sleepTimer: seconds left or 0, resources_sha}`, `endpoints/main_page.cpp`), `/simple.html`, `/restart`, `/version_info.json`, `/favorite_color.html?code=`, `/get_favorites`, `/new_favorite?white=` (both: `color` is always HSVW, regardless of `webMode`), `/apply_favorite?code=`, `/invalidate_cache`, `/delete_cert`, `/get_tailored_scaling`, `/animations.json`, `/stop_animation` (builtin animation, randomness 0), `/default_animation` (builtin animation, modifiers 1), `/animation_scaling.json`, `/setup/knobs?token=[&reset=1]` (raw knob statistics, wizard keep-alive)
POST: `/config.json` (schema `main`), `/connect_to` (`wifi-entry`), `/color.json` (`color-channels`; missing channels keep the current values, responds with the color like GET), `/simple.html` (form ch0..ch3, 0–15), `/update` (OTA; the whole file in one request or, from the web panel, `?offset=&total=` parts of 64 KB confirmed one by one - see `updatePart()` in `endpoints/update.cpp`: the browser's own upload progress only counts its network buffers, up to half of the file ahead of the device in a test; the last written part sent again is only confirmed, because browsers repeat a request after a broken keep-alive connection; body timeout 15 s via `HTTPRequest::setBodyTimeout()` - other requests 2 s - a cut-off upload is aborted and logged, never activated), `/save_favorites` (`favorites-list`), `/animations.json` (`animations-list`), `/start_animation` (`animation-start`), `/test_animation` (`animation-sequence`), `/animation_scaling.json` (`animation-scaling`), `/sleep_timer.json` (`sleep-timer`: a number of seconds 0–7200, raised to the fade-out time; responds with the seconds really set, `endpoints/main_page.cpp`), `/setup/output` (`setup-output`: token, duty[4], invert, frequency)
All other paths → static resources (`server::sendResource`), 404 or 302 (captive portal in AP mode), 406 for a compressed resource when the client does not accept gzip.

## Hardware

- Detected automatically at boot (`hardware::detectHardware`) by pin tests (pull-up/pull-down, shorts). Exactly one configuration should match; otherwise an error is logged and the first match is used.
- New board variant: a file in `hardware_configurations/` + an entry in `list.cpp`; the pin table in `Readme.md` and `doc/pinout-usage.ods`.
- Analog inputs: every input is read separately with `InputHardwareAction::read()`, guarded by `inputsMutex`. A new implementation (all inputs read at once into buffers) is **postponed**; its code and description (`CLAUDE.md`) are on the `no_multiplexer` branch.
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
