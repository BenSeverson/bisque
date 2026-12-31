# Bisque — Kiln Controller Firmware

## Project Overview

ESP32-S3 ceramic kiln controller. Firmware built with **ESP-IDF** (C), using **LVGL v9.6.0** for the embedded display UI. The display is a **4.0" ST7796S TFT LCD** (480x320 landscape, SPI, RGB565).

## Build & Flash

```bash
./build.sh          # Build web UI (npm ci + vite), gzip into spiffs_data/www/, then idf.py build
idf.py build        # Firmware-only rebuild (skips web UI)
idf.py flash monitor  # Flash and monitor
```

**A bare `idf.py` only works in a shell that has already sourced ESP-IDF's `export.sh`** — which non-interactive shells (agent tool calls, git hooks, `make` recipes, CI) never do, since they read no rc files and get a fresh shell per command. Sourcing it in one command and running `idf.py` in the next does *not* work; the activation is lost with the shell.

So prefer `make firmware` / `make build` / `./build.sh` over a raw `idf.py` — they source `scripts/idf-env.sh` first, which finds a local install (honoring `IDF_PATH`, else the usual `~/esp-idf`, `~/esp/`, `~/.espressif/v*/`, `/opt/` layouts) and no-ops when the shell is already activated. Note that "activated" means `IDF_PATH`/`IDF_PYTHON_ENV_PATH`/`ESP_IDF_VERSION` are exported, not merely that `idf.py` is on PATH — a shell can inherit ESP-IDF's PATH entries without the rest of the environment, and IDF 6's `idf.py` then dies on a NULL `ESP_IDF_VERSION`. For a one-off `idf.py` invocation with no `make` target, activate in the *same* command:

```bash
. ./scripts/idf-env.sh && idf.py flash monitor
```

**Never conclude ESP-IDF is unavailable from an ad-hoc shell probe, and never ship firmware changes unbuilt because you think it is.** `scripts/idf-env.sh` is the only thing that gets to answer that question — run it, or just run `make firmware` and read the error. A hand-written `ls ~/esp* /opt/esp* ~/.espressif` is not a substitute and has already produced a false negative: the shell here is **zsh**, where an unmatched glob aborts the *entire* command line with `no matches found` before any other argument is listed, so one non-existent path makes every real one invisible. (`find ~ -maxdepth 4` fails differently — the install is deeper than that.) The cost of getting this wrong is high and silent: `tests/host/` links a handful of components, so a change to `api_handlers.c`, `ws_handler.c`, `main/`, or anything else outside that set is **completely uncompiled** by `make test`. "CI will catch it" is not a verification step.

Build profile: `./build.sh` builds release (`-O2`) by default. `BISQUE_PROFILE=debug ./build.sh` overlays `sdkconfig.defaults.debug` (`-Og`, full assertions, and the LVGL on-screen FPS/heap overlays) for on-device profiling.

Web UI demo: `cd web_ui && npm run build:demo` produces a static, serverless build (`BISQUE_DEMO=true` → the `__DEMO__` flag) that bundles the in-browser kiln simulator (`web_ui/mock-server/`, shared with the dev server via the browser-safe `router.ts`/`installDemo.ts`) and is published to GitHub Pages (`https://benseverson.github.io/bisque/`) by `.github/workflows/pages.yml` on every push to `main`. The simulator is loaded via a `__DEMO__`-gated dynamic import, so it is tree-shaken out of the firmware build and flash size is unaffected. Hardware-only controls (OTA, Wi-Fi setup, relay test) are hidden in the demo. Because that import is tree-shaken out of every non-demo bundle, the ordinary `npm run build` cannot catch a break in it — CI's `lint-web` job runs `make web-demo` so a broken demo fails the PR rather than the post-merge Pages deploy.

**The kiln in the demo and the mock server is the firmware.** `simulator/kiln/` links the real `firing_engine`, `pid_control`, `safety`, `cone_table` and JSON builders (over the `tests/host/stubs` ESP-IDF stand-ins) to a simulated kiln, `kiln_plant.c`, on a virtual clock. `tests/host/test_kiln_sim.c` runs it natively; `make sim-wasm` compiles it to `web_ui/mock-server/kilnWasm.generated.ts`, which is committed so web work needs no C toolchain. So firing behavior is never written in TypeScript: change the C, run `make sim-wasm`, commit the result. `web_ui/test/kilnWasm.test.ts` fails when any file in `simulator/kiln/sources.txt` has changed since. What is *not* real there: the MAX31856 driver, FreeRTOS scheduling, flash, and the HTTP handlers. `router.ts` still imitates those, and `kiln_sim_start()`/`kiln_sim_autotune_start()` repeat the checks and wording of their handlers in `api_handlers.c`.

Build system: **CMake** via ESP-IDF's `idf.py`. Each `components/` subdirectory is an ESP-IDF component with its own `CMakeLists.txt`.

The top-level `Makefile` is a thin dispatcher over the existing scripts and `idf.py` — `make help` lists every developer entry point (`build`, `web`, `firmware`, `sim`, `test`, `lint`, `format`, `size`, `clang-tidy`, `cppcheck`, `ci`, `clean`). CI calls the same targets, so `make ci` is the closest local approximation of the PR check.

## Code Style

After editing any firmware C/H files under `main/` or `components/`, run `clang-format -i` on the changed files (or `./scripts/format.sh` to format all firmware + web sources). The CI format check uses the repo's `.clang-format`; unformatted code will fail the `clang-format` job.

`./scripts/lint.sh` (also installed as the pre-push hook via `./scripts/install-hooks.sh`) is a **subset** of CI: it runs `clang-format --dry-run` plus the web UI typecheck/lint/format checks. It does **not** run `clang-tidy` or `cppcheck`, so a push that passes `lint.sh` can still fail the `build` job's static-analysis steps. Both are available locally — `make clang-tidy` (after a firmware build) and `make cppcheck` — and are worth running on any firmware change.

Read `make clang-tidy` output with **CI's gate and nothing narrower**. The `build` job fails on any `file:line:col: warning|error:` line that is not `clang-diagnostic-*`, with **no path filter** — a finding inside an ESP-IDF header fails the PR exactly like one in `main/`. `.clang-tidy`'s `HeaderFilterRegex` (`(main|components)/.*\.h$`) would match ESP-IDF's *own* `components/` tree, so `ExcludeHeaderFilterRegex` drops anything under an `esp-idf/`, `esp/idf/` or `managed_components/` path; without it, IDF 6.1 + esp-clang 21 report ~2,900 `bugprone-macro-parentheses` hits from IDF headers. Grepping the local report down to `$PWD/(components|main)/` has already produced a false green once (the 6.1 bump passed locally and failed CI), so check the unfiltered count:

```bash
grep -E ':[0-9]+:[0-9]+: (warning|error): ' warnings.txt | grep -vc clang-diagnostic-
```

`readability-redundant-declaration` is an error here, and it is the one that bites on refactors: declaring a function in both `web_server.h` and `api_json.h` is silent until some translation unit includes both. Declare each function in exactly one header.

## Testing

```bash
make test        # Everything portable: test-host + test-web
make test-host   # Unity C unit tests via ctest (tests/host/, no hardware needed)
make test-web    # Vitest — depends on `fixtures`, which must run first
make fixtures    # Regenerate JSON API fixtures from the C code
make test-ios    # XCTest on a simulator — macOS + Xcode only, NOT part of `test`
```

The web tests are **contract tests against the firmware**: `make fixtures` builds the `api_fixtures` target from `tests/host/` to emit real JSON from the C serializers, and Vitest asserts the web UI parses it. `test-web` depends on `fixtures`, so run it via `make` rather than `npm run test:run` directly. Host tests cover PID, cone table, firing helpers, firing scenarios (via `plant.c`, a simulated kiln thermal model), and API JSON.

Missing or stale fixtures **fail** the contract suite rather than skipping it (#173), so `npm run test:run` / `vitest --watch` can't quietly go green having validated nothing. Alongside the JSON, `make fixtures` writes `_manifest.json` with a SHA256 of every source that can change the emitted bytes — the list lives in `tests/host/fixture_sources.txt` (add a file there when a new source starts feeding a `build_*_json()`), and the test re-hashes it. Editing a serializer without regenerating is therefore a failure with a "run `make fixtures`" message. `BISQUE_SKIP_CONTRACTS=1` is the explicit opt-out for environments where the C build can't run.

The zod schemas those tests validate against live in **`web_ui/src/app/schemas/`** — `api.ts` for REST response shapes, `ws.ts` for the WebSocket frames, `kiln.ts` for the form/import schemas — and they are the single source of truth for the frontend's types too: `StatusResponse`, `SystemInfo`, `WifiInfo`, `OtaStatus`, `TempUpdateData`, `FiringProfile`, `KilnSettings` and friends are `z.infer`red from them and re-exported by `services/api.ts` / `services/websocket.ts` / `types/kiln.ts` (#176, #174). Change a response shape in the schema only; the interfaces follow, and every call site that no longer matches fails `npm run typecheck`. The schemas are imported for their types alone, so they stay tree-shaken out of the bundle — verified byte-identical output.

Every payload the device emits — including the WebSocket frames and `/system`, `/wifi`, `/ota/check`, `/ota/status` — goes through a `build_*_json()` in `api_json.c`, never inline `cJSON_Add*` at the handler. That is what makes it fixture-dumpable from the host; JSON assembled in `api_handlers.c` or `ws_handler.c` cannot be, and is invisible to the contract test by construction (#174). Handlers gather ESP-specific inputs into a plain struct and delegate. The contract test also rebuilds each schema `.strict()` before checking the fixtures, so a *new* firmware field is a failure until the schema models it — the app-facing schemas stay non-strict so a newer kiln still parses in an older tab.

**Device log / diagnostics bundle (#189).** `components/device_log` chains an `esp_log_set_vprintf()` hook that tees every `ESP_LOGx` line into a fixed RAM ring (`CONFIG_KILN_LOG_BUFFER_BYTES`, default 6 KiB) while still writing to the UART; `GET /api/v1/log` serves it. The line-assembly and eviction rules live in `log_sink.c` — no ESP-IDF, caller-supplied storage, caller-held lock — precisely so `tests/host/test_log_sink.c` can drive them; `device_log.c` is only the hook, the mutex and the allocation. RAM, not SPIFFS: a firing logs continuously and rotation would spend the flash's erase budget, so the buffer does not survive a reboot. Settings → Diagnostics → **Download Diagnostics** bundles `/log` + `/system` + `/settings` into one JSON file via `utils/diagnostics.ts`, which is built from `Promise.allSettled` on purpose — a kiln on firmware older than `/log` 404s it, and the bundle records the failed section in `errors` rather than downloading as if it were complete. Nothing secret goes in: it takes the `/settings` *response*, where the firmware has already replaced the API token with `apiTokenSet`.

Error bodies are part of the contract too: the firmware answers a failed request with the bare message (`httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing ssid")`), no JSON envelope, and the mock-server's `apiError()` matches it verbatim. `services/api.ts` reads `res.text()` on any non-2xx, so a wrapped body would show up in the toast braces and all.

**Component and hook tests** run in the same `app` (jsdom) project via `@testing-library/react` (#172). Four pieces of wiring make them work, and all four are easy to trip over:

- `src/app/test/setup.ts` is the project's `setupFiles`. Because `globals: false`, jest-dom's matchers and Testing Library's `cleanup` do not self-register — it attaches both, plus the browser APIs jsdom lacks and Radix calls unconditionally (`ResizeObserver`, `matchMedia`, pointer capture, `scrollIntoView`). A component that fails on layout measurement before rendering anything is almost always a missing entry here.
- `vitest.config.ts` defines `__DEMO__: false`. Components branch on it to hide hardware-only controls; without the define a component test crashes on an undefined global.
- `src/app/test/queryWrapper.tsx` builds the React Query provider. `gcTime: Infinity` is deliberate — an entry seeded with `setQueryData` has no observer, and a zero gcTime collects it before an assertion can read it back.
- jsdom's `window.location` is unforgeable, so anything needing a different page URL (the wss:// upgrade in `websocket.secure.test.ts`) needs its own file with a `@vitest-environment-options` docblock rather than a redefine.

`services/websocket.ts` is tested against a fake `WebSocket` under fake timers, and the reconnect assertions count `vi.getTimerCount()` rather than sockets: `connect()`'s own idempotence swallows surplus timers that fire in the same tick, so counting sockets would pass with the scheduler's dedupe guard deleted.

## Display Simulator

```bash
make sim          # cmake -S simulator -B simulator/build && bisque_sim --diff
make sim-verify   # same build, then bisque_sim --verify (state assertions, no pixels)
```

Builds the LVGL UI against SDL2 on the host and renders each scene, diffing it against the baselines at `docs/screenshots/lcd-<scene>.png`. **Use this to validate any `components/display/` change without flashing hardware.** `bisque_sim --screenshot` rewrites those baselines — run it (and eyeball the result) when a UI change is intentional, since the README screenshots come from the same files.

**Pixel diffing has a blind spot, so `--verify` complements it.** The chart's "actual" temperature series is drawn with 0x0 point markers, so plotted points at non-adjacent indices are invisible in a capture — a wiped chart and a populated one can render identically. Stale cached state (e.g. a peak temperature carried between firings) likewise only shows up across a multi-step sequence no single scene expresses. `--verify` drives `dashboard_update()` through those sequences and asserts on the resulting LVGL tree (chart series contents, label text), exiting non-zero on failure. Add a check there — not a new baseline — when a fix is about *state surviving a transition* rather than appearance. It runs in CI ahead of the pixel diff so a state regression is reported on its own rather than buried in a wall of screenshot failures.

**Captures come from an offscreen SDL render target, never the window back buffer.** LVGL's SDL driver presents at the end of every flush, and a presented back buffer is invalidated by definition — `SDL_RenderReadPixels` on it returns a recycled swapchain image (two presents stale on macOS/Metal), which made `--diff` compare each scene against the wrong baseline (#196). `read_current_pixels()` in `simulator/main.c` binds its own render target instead. `--diff` and `--screenshot` both run `capture_self_test()` first, which draws two known full-screen colours and asserts each capture returns the colour just drawn, so a regression of that class fails with one line naming the harness instead of 15 bogus scene diffs.

`init_lvgl_sdl()` installs the device theme with `ui_theme_init()`, exactly as `display_init.c` does. Until 2026-12 it did not, so every baseline (and README screenshot) showed LVGL's stock theme rather than what the LCD draws; anything display-side that `display_init.c` sets up has to be mirrored there too.

ESP-IDF calls are stubbed in `simulator/mock_esp.c`, and the simulator has its own `simulator/lv_conf.h` — LVGL config changes must be mirrored there or the sim silently diverges from the device.

## iOS App

`ios/Bisque/` is a SwiftUI app (iOS 17+, Swift 6) for full remote control, plus a `BisqueLiveActivity` target. The Xcode project is **generated by XcodeGen** — edit `ios/Bisque/project.yml`, not `Bisque.xcodeproj`, then:

```bash
cd ios/Bisque && xcodegen generate && open Bisque.xcodeproj
cd web_ui && npm run mock-server   # HTTP + WS on :8080; tap "Use Mock Server" in the sim
```

Versioning for firmware, web UI, and iOS is unified off git tags via `scripts/version.sh`.

`ConnectionView` lists kilns found by `Networking/KilnDiscovery.swift` rather than
asking for an IP address. The firmware advertises `_http._tcp` with **no TXT
record** (`main/main.c`), so a browse result is only a candidate: each one is
resolved (via an `NWConnection` to the service endpoint — there is no
resolve-only API) and then probed with a real `GET /api/v1/status`. A `401`
counts as a kiln only when `WWW-Authenticate` or the Bonjour instance name says
Bisque, otherwise every password-protected device on the LAN would list as one.
If you change the mDNS advertisement or the auth challenge in
`components/web_server/api_handlers.c`, that classifier is what breaks.

A connection remembers both the address and the Bonjour instance name behind
it. The address is what the next launch dials; the name is the fallback for when
a DHCP lease has moved the kiln, in which case `connect()` re-resolves the name
once and retries. That retry fires only after an *unreachable* result and only
when the resolved address actually differs — a 401 means the kiln was found, and
a kiln that is simply off should fail once, not twice. A hand-typed address
carries no service name, so it never re-resolves.

Discovery needs `NSBonjourServices` and `NSLocalNetworkUsageDescription`; both
live in `project.yml` under `targets.Bisque.info.properties` — `Bisque/Info.plist`
is **generated** from it by xcodegen, so edit the yml and regenerate.

iOS unit tests live in `ios/Bisque/BisqueTests/` and run via `make test-ios`.
They are **not** in `make test` — that runs in the Linux container CI uses for
firmware and web, and these need a Mac with a simulator. `scripts/pick-simulator.sh`
chooses the destination at run time so no device name is pinned.

`FirmwareContractTests` is the iOS half of the same firmware contract the web
UI checks (#154): it decodes the `make fixtures` JSON with the app's own
`Codable` models, so a renamed or retyped key fails the build rather than
reaching a user as `APIError.decodingError`. `test-ios` therefore depends on
`fixtures`, exactly as `test-web` does, and missing or stale fixtures **fail**.
`BISQUE_SKIP_CONTRACTS=1 make test-ios` is the opt-out, and the target has to do
two things to honour it: drop the `fixtures` prerequisite (a prerequisite runs
whatever the recipe would have, so it would otherwise start the very C build the
flag exists to avoid) and re-export the flag as
`TEST_RUNNER_BISQUE_SKIP_CONTRACTS` — xcodebuild forwards that prefix and
nothing else, so the plain name set on a bare `xcodebuild test` never reaches
the simulator and the suite runs anyway. Three tables in that file must stay
honest, and each one fails loudly when it doesn't: `decoded` (fixture → model),
`notModelled` (endpoints iOS deliberately doesn't call), and `knownUnmodelled`
(fields the firmware emits that the app drops — `Codable` ignores unknown keys
silently, so this is the Swift stand-in for the web schemas' `.strict()` pass).
A new fixture fails until it lands in one of them. The fixtures are read off
disk via `#filePath` rather than bundled as a resource: `tests/host/build/`
doesn't exist when xcodegen generates the project, so it can't be declared one.

Two gotchas
worth knowing before you debug the wrong thing: `BISQUE_MARKETING_VERSION` /
`BISQUE_BUILD_NUMBER` must be set or the simulator refuses to install the app
(empty `CFBundleVersion` on the Live Activity extension, reported as
"bundleVersion must be set in placeholder attributes"), and xcodegen must run
*without* them so the committed pbxproj keeps its `${BISQUE_*}` placeholders —
xcodebuild expands those from its own environment. The `test-ios` target handles
both.

**CI builds iOS on `macos-26` (Xcode 26.x); a current Mac may already be on
Xcode 27.** Even a one-major gap is wide enough to compile differently, so a
green `make test-ios` locally is not proof CI will pass. The one that has
already bitten (when CI was still on Xcode 16): `XCTestCase.setUp()` /
`tearDown()` are nonisolated in the Xcode 16 XCTest and `@MainActor` in the
Xcode 26 one, so an override touching `@MainActor` test state built locally and
failed on CI. Avoid overriding them — set fixtures up inside each test instead.

## Project Structure

```
components/
  app_config/       # Pin definitions, hardware constants
  display/          # LVGL UI — all screens, init, task loop
  firing_engine/    # Firing profile execution, PID integration
  pid_control/      # PID temperature controller
  thermocouple/     # MAX31856 SPI thermocouple driver (2 channels)
  safety/           # Safety watchdog, over-temp protection
  history/          # Firing history storage (NVS)
  cone_table/       # Ceramic cone temperature lookup
  device_log/       # In-RAM log ring behind GET /api/v1/log
  web_server/       # HTTP API server
  wifi_manager/     # Wi-Fi provisioning
  ota/              # GitHub-backed OTA firmware updates
main/               # Entry point, task creation
web_ui/             # Frontend web dashboard (separate from LVGL UI)
ios/Bisque/         # SwiftUI companion app (see below)
simulator/          # Host LVGL/SDL2 build of the display UI
simulator/kiln/     # Real firing engine + simulated kiln, for the web demo and host tests
tests/host/         # Unity host unit tests + API fixture generator
hardware/kicad/     # Generated KiCad project for the single-board PCB
docs/               # Pin map, task/timer map, roadmap, screenshots
spiffs_data/        # SPIFFS filesystem image for web assets
partitions.csv      # ESP32 partition table (16MB, OTA-enabled)
Makefile            # Dispatcher over every dev entry point (`make help`)
```

### Web UI icons (PWA)

`web_ui/public/` holds the favicon, apple-touch-icon, manifest icons, and
`manifest.webmanifest` — Vite copies the directory verbatim into the bundle, so
these ship in SPIFFS and are served by the static handler.

The PNGs are **generated, committed artifacts**. Edit the SVG sources in
`web_ui/icons/` (or `web_ui/public/favicon.svg`, which is hand-written and
shipped as-is), then:

```bash
make web-icons
```

That rasterizes with whichever of rsvg-convert / cairosvg / `sips` is installed,
then losslessly re-encodes via `scripts/optimize_png.py` — macOS `sips` writes
unfiltered RGBA PNGs, which costs ~4.5x on the gradient icons. It is deliberately
**not** part of `build.sh` or CI, so no SVG rasterizer sits on the critical path
of a firmware build; regenerate and commit by hand.

Icon art mirrors the app's own header logo (the Lucide `Flame` on an
orange→red gradient tile), *not* the LCD splash mark in
`components/display/assets/` — the two brand marks differ on purpose. Keep the
theme colours in `index.html`, `manifest.webmanifest`, and `THEME_COLORS` in
`src/app/utils/theme.ts` in agreement; `web_ui/test/pwaAssets.test.ts` enforces
that, and that every referenced icon file actually exists.

Anything new under `www/` that should be gzipped needs adding to the `find` in
**both** `build.sh` and the Makefile's `gzip` target, and to `get_mime_type()` in
`components/web_server/web_server.c`.

## Display / UI System

### Hardware

- **Panel:** ST7796S, 480x320px (landscape), 16-bit RGB565, BGR byte order
- **Interface:** SPI @ 40 MHz (SPI2_HOST)
- **Pins:** MOSI=11, SCLK=12, CS=8, DC=9, RST=46, BL=3 (active-high)
- **Input:** 5-way nav switch (`KILN_PIN_BTN_UP`/`_DOWN`/`_LEFT`/`_RIGHT`/`_SELECT`, read via `APP_PIN_BTN_*`), active-low with pull-up, 50ms debounce. The rev B board also has three protected dry-contact inputs (`IN1`/`IN2`/`IN3`: lid switch, gas-flow interlock, spare — see below) and the touch controller's `T_CS`/`T_IRQ` (no touch driver yet). Do not reuse the rev A nav-button map.
- **GPIO numbers live in exactly three places:** U1's labels in `hardware/kicad/sheets/mcu.kicad_sch` (the board), the `KILN_PIN_*` defaults in `main/Kconfig.projbuild` (firmware, and every one is reconfigurable), and the table in `docs/pin-assignments.md` §1 (for reading). `check_pinmap.py` (`make pcb-check-portable`, in CI) fails unless all three agree. Everywhere else — comments, Kconfig help text, READMEs, design notes, this file — name a pin by its net or Kconfig symbol and link the table; a GPIO number is only appropriate for a fixed property of the silicon (strapping pins, the USB pair, PSRAM-reserved pins).
- **Lid switch (`CONFIG_KILN_PIN_LID_SWITCH`, defaulting to the rev B PCB's J11 protected-input terminal; set -1 if not fitted — an enabled but unwired input reads open and holds the SSR off, so it needs a switch or a jumper to GND):** a lid/door interlock (#83). Responsibility splits across two components and it is easy to put a change in the wrong one: **`safety` owns the pin** (polarity, the asymmetric debounce in `safety_helpers.c`, and a hard SSR gate in `ssr_window_apply()` beside the emergency-stop gate), while **`firing_engine` owns the policy** — it reads `lid_mode` from `kiln_settings_t` and decides what an open lid means for firing status and the program clock. Three modes: `warn` (report only), `pause` (hold the program, auto-resume on close — the ceramic convention, and the default) and `interlock` (elements off, program keeps running — the heat-treat oven convention, where the door is opened at temperature by design). Two non-obvious consequences: `interlock` advances the elapsed accumulator itself because its early return never reaches the bottom of the tick, and it re-arms the not-rising window on lid close, since a long door-open is a real stall by that watchdog's measure. Reported as `lidOpen`, **omitted entirely when no switch is fitted**, exactly as `ventActive` is. It is a supplementary interlock, not a safety device — the real protection is a mechanical microswitch in series with the element contactor, and the Kconfig help says so.
- **Rendering:** Partial refresh, double-buffered DMA (30 rows), ~30 FPS

### LVGL Configuration

- LVGL v9.6.0, `LV_OS_FREERTOS` (LVGL lock API)
- Color depth: 16-bit, `LV_COLOR_16_SWAP=y`
- Memory pool: 24KB (`CONFIG_LV_MEM_SIZE=24576`, in bytes, in `sdkconfig.defaults` — the old `_KILOBYTES` option is deprecated in LVGL 9.6 and warns under `-Werror`)
- Fonts enabled: Montserrat 24, 36, 48 (default: 24)
- Widgets in use: label, chart, button, buttonmatrix, obj (containers/dots). `lv_list` is deprecated in LVGL 9.6 and compiled out (`LV_USE_LIST=n`): a list is `ui_make_list()` (an `lv_obj` flex column) holding `ui_make_list_row()` buttons.
- Layout: mostly absolute positioning via `lv_obj_set_pos()`/`lv_obj_align()`. Flex (`LV_USE_FLEX`) is enabled and used by `modal_profile_picker.c` to stack each list row's name+subtitle; grid is compiled out.
- Theme: a custom theme registered via `lv_display_set_theme()`. Source: `components/display/ui_theme.c`. It applies shared `lv_style_t` defaults by widget class — screen baseline (white bg, black text, base font), plain panels (transparent + chrome-free), buttons (radius + bg_opa + focused outline), chart parts (frame + grid + items + indicator). Lists are the exception: a list and its rows are a plain `lv_obj` and `lv_button`, so `apply_cb` cannot tell them apart from other panels and buttons, and `ui_make_list()`/`ui_make_list_row()` apply the list styles themselves via `ui_theme_style_list*()`. Tweak the styles there to retune the whole UI.

### Design Tokens (defined in `components/display/ui_common.h`)

**Colors:**
| Token | Value | Usage |
|---|---|---|
| `UI_COLOR_BG` | `#FFFFFF` | Screen backgrounds |
| `UI_COLOR_TEXT` | `#000000` | Primary text |
| `UI_COLOR_TEXT_DIM` | `#5C5C5C` | Secondary/dimmed text |
| `UI_COLOR_HEATING` | `#E07A00` | Heating status, chart line |
| `UI_COLOR_HOLDING` | `#E0B800` | Holding status |
| `UI_COLOR_COOLING` | `#1E66D0` | Cooling status |
| `UI_COLOR_ERROR` | `#CC1F1F` | Error status |
| `UI_COLOR_COMPLETE` | `#1E9E3A` | Firing complete |
| `UI_COLOR_PAUSED` | `#E0B800` | Paused (same as holding) |
| `UI_COLOR_IDLE` | `#1E9E3A` | Idle/ready (same as complete) |
| `UI_COLOR_AUTOTUNE` | `#E07A00` | PID autotune (same as heating) |
| `UI_COLOR_SURFACE_1` | `#F2F2F2` | Chart background, low-elevation surfaces |
| `UI_COLOR_SURFACE_2` | `#E6E6E6` | Control backgrounds (button matrix, etc.) |
| `UI_COLOR_BORDER`    | `#BFBFBF` | Borders, chart grid, focus outlines |
| `UI_COLOR_BUTTON_BG` | `#D9D9D9` | Button face |
| `UI_COLOR_ON_ACCENT` | `#000000` | Text on warm-accent surfaces (orange buttons, focused list item, status-pill default) |
| `UI_SPLASH_BG` | `#FFFFFF` | Splash bg |
| `UI_SPLASH_WORDMARK` | `#000000` | Splash wordmark |
| `UI_SPLASH_SUBTITLE` | `#444444` | Splash subtitle |
| `UI_SPLASH_STATUS` | `#666666` | Splash status text |
| `UI_SPLASH_VERSION` | `#999999` | Splash version label |

**Fonts:**
| Token | Font | Size | Usage |
|---|---|---|---|
| `UI_FONT_BIG` | Montserrat | 48px | Home temperature |
| `UI_FONT_MEDIUM` | Montserrat | 36px | Screen titles, chart temp |
| `UI_FONT_SMALL` | Montserrat | 24px | Labels, buttons, secondary info |

**Dimensions:**
| Token | Value |
|---|---|
| `UI_LCD_W` | 480px |
| `UI_LCD_H` | 320px |

### Screen Architecture

**Single adaptive dashboard.** `components/display/dashboard.c` owns one full-screen layout that swaps content based on `firing_progress_t::status` (idle vs. heating/holding/cooling/etc.). `dashboard_update()` is called every 500ms by `display_task`.

**Modal stack on top.** `components/display/modal.c` provides a frame stack parented to `lv_layer_top()`:

- `dashboard_modal_open(builder, ctx)` — push a frame; the builder populates widgets and they auto-join the modal's input group.
- `dashboard_modal_close()` — pop top; rebuilds parent if any.
- `dashboard_modal_close_all()` — used when an action commits (Start/Stop) to dismiss the workflow.

Existing modal builders: `modal_profile_picker.c`, `modal_action_menu.c`.

**No "new screens".** Either extend `dashboard.c` (if the surface is status-driven) or add a modal builder in `components/display/modal_*.c` and push it via `dashboard_modal_open()`. Builders run under the LVGL lock; pass long-lived (static/global) ctx, never stack data.

**Input model — joystick is a pure navigator.** The 5-way switch only ever moves focus or activates the focused widget; there is no "back via LEFT" gesture. Every dismissible modal must include a visible **Cancel** button — the user navigates to it like any other control and presses SELECT to close the frame.

- UP / LEFT → `lv_group_focus_prev()` on the active group
- DOWN / RIGHT → `lv_group_focus_next()` on the active group
- SELECT → activate the focused widget
- LEFT/RIGHT alias UP/DOWN so the user doesn't have to know which axis a layout uses (vertical lists, horizontal Start/Cancel pairs — both work).

Plumbing: the dashboard parks an invisible focusable trap (`s_select_trap`) in `g_input_group` so SELECT on the bare dashboard fires `LV_EVENT_CLICKED` and opens the contextual modal; modals swap the indev to `g_modal_group` while open. UP/DOWN and SELECT flow through LVGL's encoder driver; LEFT/RIGHT are polled outside LVGL via `display_consume_left_press()` / `display_consume_right_press()` and dispatched in `display_task::route_lr_focus()` to `dashboard_modal_nav_left/right()` (modal active) or `lv_group_focus_prev/next(g_input_group)` (dashboard).

### Icons & Images

- `LV_SYMBOL_RIGHT` (chevron "→") is used as a target-temperature prefix.
- Compile-time embedded bitmaps (static `lv_image_dsc_t` C arrays generated by `lv_img_conv` or the LVGL online converter) are permitted. The startup splash uses one — the flame icon at `components/display/assets/flame_icon.c`.
- **Runtime image decoders** (PNG/JPEG/BMP file decoders — `LV_USE_LODEPNG`, `LV_USE_BMP`, `LV_USE_TJPGD`, etc.) are **not** enabled and should not be turned on; each adds significant flash. Reach for an embedded bitmap only when LVGL primitives or symbols would be too lossy.

### Styling Conventions

- **Default styling comes from the theme** (`ui_theme.c`) and the shared widget helpers (`ui_widgets.h`: `ui_make_label`, `ui_make_button`, `ui_make_separator`). Use them. New label/button/separator call sites should not hand-roll `lv_label_create` + `lv_obj_set_style_*` boilerplate.
- **Tune defaults centrally.** Adjust the `lv_style_t`s in `ui_theme.c` to change all themed widgets at once. Add new shared styles there if a recurring composite emerges.
- **Inline `lv_obj_set_style_*()` is for runtime-dynamic state**, not visual defaults. Legitimate uses today: status-bar color updates driven by `firing_status_t`, the modal overlay's 90% opacity, splash's light palette overrides, and per-instance button bg colors used as a semantic flag (ERROR / HEATING / BUTTON_BG).
- New visual tokens belong as `UI_COLOR_*` / `UI_FONT_*` macros in `ui_common.h`; reference them from `ui_theme.c` styles, not hard-coded at call sites.
- Status colors map via `ui_status_color(firing_status_t)` helper.
- Status labels map via `ui_status_label(firing_status_t)` helper.
- All LVGL access (dashboard create/update, modal open/close) must happen with LVGL locked via `lv_lock()` / `lv_unlock()`; `lv_timer_handler()` locks internally when `LV_OS_FREERTOS` is enabled.

## Hardware

**KiCad PCB:** `hardware/kicad/` holds a full KiCad project (schematic + routed 4-layer board, 100 × 100 mm) for a single-board version of the controller — ESP32-S3-WROOM-1U-N16R2 module (U.FL external antenna, quad PSRAM), 2× MAX31856 thermocouple front-ends, dual 24 V SSR drive (opto-driven high-side LP2309LT1G P-FETs with the `−` pin on board GND, a third one as the watchdog's 24 V cutoff — containment, NOT an isolation barrier), a diode-free power path (Q8 P-FET reverse-polarity, U12 TPS2116 mux in **priority mode** so a 5.25 V USB host cannot take the SSR terminals from the buck), a ULN2003 aux bank, a single-channel CT front-end read by the ESP32's ADC1 (burden, mid-rail bias, RC filter; rev C removed the ADE7953 and the status LED) and USB-C, targeting JLCPCB assembly. The two MAX31856s are **mirrored on purpose** (U3 rot 270, U5 rot 90) so the SPI bus lives in one channel between them. See `hardware/kicad/README.md` for the board and `hardware/kicad/DESIGN-NOTES.md` for the reasoning behind every block, which used to sit beside a connectivity table and now sits there.

**The KiCad files are the design.** Since 2026-10-06 nothing regenerates them from a table. `bisque-controller.kicad_sch` plus `sheets/*.kicad_sch` (hierarchical: power, mcu, kiln (thermocouples + SSR drive + watchdog), io, ct; mounting holes and fiducials sit on the root; nets cross sheets as hierarchical labels and sheet pins wired on the root, rails as power symbols, and no global labels at all — the root sheet is the block diagram) own connectivity, values, footprints and sourcing fields; `bisque-controller.kicad_pcb` owns placement and copper. Edit either in the KiCad GUI, through Konnect, or with a script — a hand edit is never overwritten. The derived direction is one-way and these are the entry points:

- `make erc` runs KiCad's ERC over the schematic with every severity and fails on any violation; the project has no ERC exclusions (the shared-MISO MAX31856 uses the project symbol `bisque:MAX31856` with a tri-state SDO instead) and promotes library-mismatch, off-grid and duplicate-label-name findings to errors. It is a pre-commit habit, not a CI gate.
- `make pcb-netlist` exports and stamps `bisque-controller.net` (committed, so CI's portable checkers read connectivity without `kicad-cli`; `check_netlist_fresh.py` fails on a stale copy).
- `make pcb-sync` is "Update PCB from Schematic" as a script (`generator/sync_board.py`): refs added (parked east of the outline — place them), removed, swapped in place, pads re-netted, value/DNP set. It never moves a footprint or touches copper; copper on a net the schematic dropped is reported. The silk it owns lives in the PCB group **`generated`** and is re-derived from where the parts are each run; a **locked** group member is kept, a **locked footprint** keeps its designator where it is (KiCad has no per-field lock, so the footprint's lock is the signal), and any text outside the group is yours and an obstacle to the placer. A board with no `generated` group is refused (undo the Ungroup; `--adopt-legacy` is the one-time migration and adopts every unlocked silk text). A part the schematic gained is parked east of the outline with no legend until placed; a schematic pin with no pad on the footprint stops the sync before anything is written. Zones are created only if missing; stack-up, layer types, net classes and title block are applied idempotently; KiCad fills, DRCs and writes the file in its own order so a GUI save afterwards is a no-op. `check_sync_idempotent.py` proves all of that in `pcb-check`.
- `make pcb-route` routes every unconnected net over the live board, or `NETS=a,b` after ripping up those nets' unlocked copper; everything else is fixed. The in-house A* (`router.py`, ~10 s a net, signal nets only - unconnected GND/+3V3 pads are skipped with a note; a net that fails is not saved) is the default; fine-pitch escape stubs (`gen_pcb.FANOUT` parts) survive a rip-up because the grid cannot reach a 0.5 mm-pitch pad any other way, and the router treats the far end of existing same-net copper as the terminal. `ROUTER=freerouting` is experimental — from a full rip-up neither 2.3.0 nor 2.5.0 finishes this board in ~20 min (the in-house router leaves about as many nets in 50 s); never pass it `-inc` to protect fixed copper (Freerouting then routes straight through it) or `-l` (2.5.0 reads it as a log path and dies without a session). The USB pair, the U12 escapes, the `CT_SENSE` link from U1 to C58 and the stitch vias are **locked** on the board; lock anything you hand-route and no tool here will take it.
- `make pcb-check` is the gate (`pcb-check-portable` is CI's standard-library subset; the rest need KiCad). `make pcb-fab` regenerates gerbers/BOM/CPL/PDFs and `make pcb` runs sync + fab + check + render.

Things that are still true and still bite: `check_netlist.py` (portable, in CI) diffs the committed netlist against every pad net on the board, so an unsynced schematic edit fails CI, and `netlist.py` refuses two sheet-local labels that would share one board net name. The CPL rotations are per-LCSC-part (`gen_jlc.JLC_PLACEMENT`, fitted by `check_jlc_placement.py` against LCSC's real land patterns — never go back to a package-family table). 3D models are vendored under `${KIPRJMOD}/3dmodels/` and `check_3dmodels.py` fails on a missing one, because `kicad-cli pcb render` silently omits a part it cannot find. The physical stack-up is patched into the file text by `gen_pcb.apply_stackup()` (KiCad 10's Python does not wrap `BOARD_STACKUP`) and `check_pcb.py` pins it, because the USB pair's 93.1 Ω is only true on that press. `make pcb-check-portable` runs in CI; the full set does not, because a KiCad install costs minutes per run. 3D renders are content-addressed (`3d/.render-stamp`), since the raytracer is not reproducible; `make pcb-render FORCE=1` overrides.

**How to update:**
- A pin change belongs in `main/Kconfig.projbuild`, then on U1's pin in the schematic and in `docs/pin-assignments.md`; `make pcb-sync`, and `make pcb-check`'s `check_pinmap.py` asserts Kconfig and the schematic agree (CI runs it).
- A part change is a schematic edit (symbol, Value, Footprint, LCSC/MPN fields) plus `gen_jlc.LCSC` for sourcing, then `make pcb-sync`, place the parked part, `make pcb-route NETS=…` or route by hand, `make pcb-check`.
- Regenerating anything requires **KiCad 10+** (`pcbnew` Python module + `kicad-cli`); KiCad 7/9 are not supported.
