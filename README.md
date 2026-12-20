# DripDrop

An ESP32-based irrigation controller with a REST API, scenario-based automation, MQTT, and a React dashboard ([dripdrop-control](https://github.com/mattiasnorell/dripdrop-control)) served from the device.

## Features

- Control up to 4 relays (e.g. driving irrigation valves)
- Scenario-based if-this-then-that automation with time, time-range, day-of-week, and sensor conditions
- Scenario actions can switch relays, send commands to driver modules, call external webhooks (HTTP/HTTPS), or show text on the LCD
- Repeating scenarios and an enable/disable flag per scenario; scenarios can also be run manually
- One-time timers, plus a configurable failsafe that switches off manually started relays
- I²C module support (up to 8): **sensor** modules (temperature, humidity, etc.) and **driver** modules (actuators the ESP32 commands)
- MQTT for telemetry, remote control, and event logging
- Optional 20×4 (LCD2004) I²C character display
- UDP device discovery and mDNS (`<device-name>.local`)
- NTP time synchronization with automatic DST switching (POSIX timezone rules)
- OTA updates (push over HTTP, or self-update from a release manifest)
- Config backup and restore as one JSON bundle
- WiFi provisioning over the API, with a fallback access point whenever the network is unavailable
- Crash-safe LittleFS persistence and a task watchdog
- Optional API key authentication

## Hardware

- ESP32 board (ESP32 DevKit or compatible, 4 MB flash)
- 4-channel relay module (active LOW by default)
- Solenoid valves and a power supply suited to them
- (Optional) Arduino Nano-based I²C modules on the I²C bus (SDA/SCL) — sensor and/or driver modules
- (Optional) 20×4 character LCD with a PCF8574 I²C backpack (LCD2004), address `0x27` or `0x3F`

### Default pin configuration

| Relay | GPIO Pin |
|-------|----------|
| 1     | GPIO 25  |
| 2     | GPIO 26  |
| 3     | GPIO 27  |
| 4     | GPIO 32  |

Pins are set in `RELAY_PINS` in `src/config.h`. Avoid strapping pins (0, 2, 5, 12, 15), flash pins (6–11) and input-only pins (34–39).

## Project Structure

```
dripdrop/
├── src/
│   ├── dripdrop.cpp          # setup(), loop(), mDNS, NTP
│   ├── routes.cpp/h          # HTTP route table (CORS + API key check per route)
│   ├── config.h              # Compile-time configuration
│   ├── settings.cpp/h        # Validated persistent settings and runtime status
│   ├── config_import.cpp/h   # Validate, stage and resume config restores
│   ├── types.h               # Shared structs and enums
│   ├── api_utils.cpp/h       # Shared HTTP helpers (auth, CORS, JSON responses)
│   ├── relays.cpp/h          # RelayController — GPIO control, state, change hook
│   ├── timers.cpp/h          # TimerManager — timed relay activation, manual failsafe
│   ├── scenarios.cpp/h       # ScenarioManager — persistence, CRUD, check/run
│   ├── scenario_parse.cpp    # Validate and parse scenario inputs
│   ├── scenario_json.cpp     # Measure and serialize scenarios
│   ├── scenario_eval.cpp     # Scenario condition evaluation
│   ├── scenario_actions.cpp  # Scenario action execution
│   ├── scenario_keys.h       # Scenario JSON key/value constants
│   ├── modules.cpp/h         # ModuleManager — I²C module scan, registration, readings, commands
│   ├── mqtt.cpp/h            # MqttManager — telemetry and remote control
│   ├── net_worker.cpp/h      # Background task for callUrl and MQTT connection setup
│   ├── wifi_manager.cpp/h    # WiFi station/AP state machine
│   ├── storage.cpp/h         # Atomic (write-then-rename) file writes
│   ├── display.cpp/h         # DisplayController — 20×4 I²C LCD
│   ├── DeviceDiscovery.cpp/h # UDP announce/discover
│   ├── handlers_*.cpp        # HTTP handlers, one file per API area
│   └── AppHtml.h             # WiFi provisioning page (served when no webapp is installed)
├── data/                     # LittleFS input for local PlatformIO builds
├── test/
│   ├── stubs/                # Arduino/hardware stubs for native tests
│   ├── test_api/             # HTTP handlers, OTA and configuration round trips
│   ├── test_network/         # MQTT and UDP discovery
│   ├── test_storage/         # File recovery, settings and imports
│   ├── test_modules/         # ModuleManager tests
│   ├── test_scenarios/       # ScenarioManager tests
│   └── test_timers/          # TimerManager tests
├── Dockerfile                # Build firmware and dashboard, package artifacts.tar.gz
├── docker-compose.yml        # Run the BusyBox export target with ./build mounted at /output
├── Makefile                  # Build and OTA deployment targets
├── ota.sh                    # Build, then upload firmware and dashboard per device
├── partitions.csv            # Flash layout (2 × 1.5 MiB app slots, 896 KiB LittleFS)
└── platformio.ini
```

### LittleFS layout

| Path | Contents | Written by |
|------|----------|------------|
| `/webapp/` | React dashboard (gzipped assets) | `make ota-webapp`, `/system/update` |
| `/settings.json` | Device name, WiFi, MQTT, manual on-time limit | `/system/*` API |
| `/scenarios.json` | Automation scenarios | `/scenarios` API |
| `/modules.json` | Registered I²C modules | `/modules` API |
| `/relay_names.json` | Custom relay names | `/relays/{id}` API |

Each save writes `<file>.writing`, checks its size after close and renames it over the live file. Boot discards unfinished writes. For older firmware, a parseable `.tmp` file can restore a missing original. Dashboard updates leave root config files untouched.

Scenario edits are saved after two seconds of inactivity. A power loss during this window can lose pending edits. Failed saves are retried and set `scenarioSaveFailed` in `/system/status`. Export, import, reboot and OTA flush pending edits before proceeding.

## Building

### Prerequisites

- [Docker](https://docs.docker.com/get-docker/) with Compose v2 and `make` for the standard build
- Bash and `curl` for OTA uploads
- Local PlatformIO for USB flashing, `make size` and native tests

Copy `.env.example` to `.env` if you don't already have one. Set `WEBAPP_REPO` to the dashboard Git URL. **Keep credentials out of the URL** because Docker can print it in build logs.

```env
WEBAPP_REPO=https://github.com/mattiasnorell/dripdrop-control.git
DEVICE_IPS=dripdrop.local
API_KEY=
```

For OTA, list device IPs or hostnames in `DEVICE_IPS`, separated by spaces. If the firmware has `API_AUTH_ENABLED` enabled, set `API_KEY` to the matching key. The upload script sends it as `X-API-Key`. Enabling authentication in the firmware is a separate [compile-time setting](#configuration).

### Build with Docker

Run `make build` from the project root. Docker builds the React dashboard, gzips HTML, JavaScript, CSS, SVG and JSON files, and packages the dashboard into LittleFS. The device serves compressed files with `Content-Encoding: gzip`. Docker leaves the local `data/` directory untouched.

Compose runs the `export` target with BusyBox and unpacks three outputs into `build/`. Each run replaces the previous `build/webapp/` directory.

| Output | Used by |
|--------|---------|
| `build/firmware.bin` | Firmware OTA |
| `build/littlefs.bin` | Full filesystem OTA. Contains the dashboard and replaces all saved configuration |
| `build/webapp/` | Dashboard-only OTA and `make flash-all` |

Docker can reuse the cached Git checkout when the dashboard repository changes at the same URL. To fetch the latest dashboard and refresh the outputs, run `docker compose build --no-cache build` followed by `docker compose run --rm build`. This also rebuilds the toolchain layers.

### Export a single archive

The default Dockerfile target, `artifacts`, uses `scratch` and contains only `/artifacts.tar.gz`. It has no executable. Both targets leave Node.js, Python and PlatformIO in the build cache.

To save the archive directly, set `WEBAPP_REPO` in your shell. Plain `docker build` does not load the Compose `.env` file.

```sh
export WEBAPP_REPO=https://github.com/mattiasnorell/dripdrop-control.git
docker build --build-arg WEBAPP_REPO --output type=local,dest=build .
tar -tzf build/artifacts.tar.gz
```

This writes only the archive. Use `make build` for the unpacked files.

### Makefile targets

Each OTA target builds once, then updates the devices in order. Running `./ota.sh` directly invokes `make ota`.

| Target | Description |
|--------|-------------|
| `make build` | Build firmware, LittleFS image and webapp files via Docker into `build/` |
| `make ota` | Upload firmware, wait for the device to respond, then replace its dashboard |
| `make ota-webapp` | Clear `/webapp` on the device and upload the webapp files; config untouched |
| `make ota-firmware` | Upload the firmware binary |
| `make ota-fs` | Replace the entire LittleFS image (wipes config — use with care) |
| `make wait-online` | Poll each device at `/api/v1/system/ping` without building or uploading |
| `make flash` | Compile locally and flash firmware over USB, preserving LittleFS |
| `make flash-all` | USB flash with local firmware and the dashboard from the Docker build (replaces all config) |
| `make size` | Report firmware flash/RAM usage |
| `make clean` | Remove `build/` |

### PlatformIO (without Docker)

Local `buildfs` and `uploadfs` use `data/`. To include a dashboard, populate `data/webapp/` first. Check for local configuration files before flashing. **Uploading the filesystem replaces all saved settings.**

```
pio run -e esp32dev                 # compile
pio run -e esp32dev -t upload       # compile and flash over USB
pio run -e esp32dev -t uploadfs     # flash data/ as the LittleFS image
pio device monitor -e esp32dev      # serial monitor (115200 baud)
```

### Create a merged image with PlatformIO and flash with esptool

This procedure includes the partition table and a fresh LittleFS image from `data/`. Back up device settings first.

```sh
pio run -e esp32dev
pio run -e esp32dev -t buildfs

python3 ~/.platformio/packages/tool-esptoolpy/esptool.py \
  --chip esp32 merge_bin -o dripdrop-merged.bin \
  --flash_mode dio --flash_freq 40m --flash_size 4MB \
  0x1000   .pio/build/esp32dev/bootloader.bin \
  0x8000   .pio/build/esp32dev/partitions.bin \
  0xe000   ~/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin \
  0x10000  .pio/build/esp32dev/firmware.bin \
  0x310000 .pio/build/esp32dev/littlefs.bin

esptool.py --chip esp32 -p /dev/ttyUSB0 -b 921600 write_flash 0x0 dripdrop-merged.bin
```

Replace `/dev/ttyUSB0` with your port (macOS: `/dev/cu.usbserial-*`). The merged binary can also be flashed with the [ESP Web Flasher](https://espressif.github.io/esptool-js/).

### Unit tests (no hardware needed)

```
pio test -e native
pio test -e native -f test_scenarios   # a single suite
```

Native tests compile the production sources listed in `platformio.ini` with hardware stubs. See [ESP32 verification](docs/verification.md) for memory measurements, diagnostic fields and device checks.

## Configuration

Runtime settings — WiFi credentials, device name, MQTT, and the manual on-time limit — are set through the API or the dashboard and stored in `/settings.json`.

Compile-time defaults live in `src/config.h`. The macros (`AP_SSID`, `AP_PASSWORD`, `TIMEZONE_POSIX`, `API_AUTH_ENABLED`, `API_KEY`, `MQTT_*`, `LCD_I2C_ADDR`, `UPDATE_BASE_URL`) can be overridden without editing it, in a gitignored `src/config_local.h`:

```cpp
#define API_AUTH_ENABLED true
#define API_KEY "your-secure-api-key"
```

or as build flags in `platformio.ini` (`-DAPI_KEY=\"...\"`). The other settings are constants; change them in `config.h`.

| Option | Default | Description |
|--------|---------|-------------|
| `AP_SSID` / `AP_PASSWORD` | `"DripDrop"` / `"dripdrop123"` | Fallback access point |
| `TIMEZONE_POSIX` | `"CET-1CEST,M3.5.0,M10.5.0/3"` | POSIX TZ string with DST rules. Note the inverted sign (`CET-1` = UTC+1) |
| `API_AUTH_ENABLED` / `API_KEY` | `false` / `"change-me-to-a-secure-key"` | API key authentication |
| `MQTT_SERVER`, `MQTT_PORT`, `MQTT_USER`, `MQTT_PASSWORD` | `""`, `1883`, `""`, `""` | Broker used when MQTT is enabled without a server set via the API |
| `LCD_I2C_ADDR` | `0x27` | LCD backpack address (`0x27` or `0x3F`) |
| `UPDATE_BASE_URL` | GitHub latest release | Where `/system/update` fetches `manifest.json` and files |
| `DRIPDROP_DIAGNOSTICS` | `0` | Enable extra heap, stack, queue and loop measurements in `/system/status` |
| `DEBUG_ENABLED` | `0` (set in `platformio.ini`) | Serial debug output |
| `NUM_RELAYS`, `RELAY_PINS`, `RELAY_ACTIVE_HIGH` | `4`, `{25, 26, 27, 32}`, `false` | Relay hardware |
| `MAX_SCENARIOS` | `16` | Maximum number of scenarios |
| `MAX_MODULES` | `8` | Maximum number of registered I²C modules |
| `MAX_TIMER_DURATION_SEC` | `86400` | Max timer duration (24 h) |
| `MAX_SCENARIO_DURATION_SEC` | `14400` | Max relay-on duration of a scenario action (4 h) |
| `DEFAULT_MANUAL_MAX_ON_SEC` | `3600` | Default manual on-time limit (1 h) |
| `DISCOVERY_PORT` | `4210` | UDP discovery port |
| `DISPLAY_BACKLIGHT_TIMEOUT_SECS` | `0` | LCD backlight auto-off (0 = always on) |

### WiFi behaviour

- **No credentials:** the device runs the `AP_SSID` access point; open `http://192.168.4.1` to enter WiFi credentials.
- **Credentials set:** it connects as a station. If that fails at boot, or the network is gone for 2 minutes, the access point comes up alongside it and the station is retried every minute (skipped while a client is connected to the access point, but at least every 10 minutes regardless). Once the station reconnects, the access point is turned off.
- **New credentials via `POST /system/wifi`:** applied after the response is sent; the access point stays up until the new network connects, so wrong credentials can't lock you out.

## Upgrading from earlier firmware

- **Hostname:** the mDNS name now follows the device name. A device named `garden` moves from `dripdrop.local` to `garden.local`; update saved node URLs in the dashboard, `DEVICE_IPS`, and Home Assistant. Devices still named `dripdrop` keep `dripdrop.local`.
- **Manual on-time limit:** manually switched-on relays now turn off after 1 hour by default. Raise the limit or set it to `0` with `POST /system/relays` if automations keep valves on longer.
- **Webapp:** the build now ships a gzipped webapp, which older firmware can't serve. Update with `make ota` or `ota.sh` (firmware first), not `make ota-webapp` alone.

## API Reference

Base URL: `http://<device-name>.local/api/v1` or `http://<device-ip>/api/v1`

Responses are JSON (except `/system/ip`, which is plain text). POST endpoints take a JSON body.

### Authentication

With `API_AUTH_ENABLED`, every endpoint except `/system/ip`, `/system/ping` and `GET /system/time` requires:
```
X-API-Key: your-api-key
```
A missing key returns `401`, a wrong one `403`.

### System

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/system/settings` | Snapshot with `device`, `relays`, `wifi` and `mqtt` objects matching their individual GETs (`device` matches `/system/name`). Passwords are omitted. |
| GET | `/system/status` | Firmware version, uptime, heap, WiFi, time, active relays/scenarios. `batchReads: true` advertises both snapshot routes. |
| GET | `/system/ping` | Health check — `{"message":"pong"}` |
| GET | `/system/ip` | Device IP as plain text |
| GET | `/system/time` | `{"unixTime", "synced", "formatted", "dayOfWeek"}` |
| POST | `/system/time` | Set the clock `{"unixTime": 1767225600}` |
| GET | `/system/name` | Device name |
| POST | `/system/name` | Set device name (1–63 bytes) `{"name": "garden"}` — also sets the mDNS hostname (`garden.local`) and MQTT topic prefix |
| GET | `/system/wifi` | `{"ssid", "connected", "apMode"}` |
| POST | `/system/wifi` | Set WiFi credentials `{"ssid": "...", "password": "..."}` and reconnect |
| GET | `/system/mqtt` | MQTT settings and connection status (the password is never returned) |
| POST | `/system/mqtt` | Update MQTT settings (see [MQTT](#mqtt)) |
| GET | `/system/relays` | `{"manualMaxOnSeconds": 3600}` |
| POST | `/system/relays` | Set the manual on-time limit `{"manualMaxOnSeconds": 3600}` (0 = no limit, max 86400) |
| POST | `/system/update` | Self-update (see [OTA](#ota-updates)) |
| POST | `/system/reboot` | Reboot |

The clock starts at firmware build time and scenarios use that clock. `ntpSynced` becomes true on an SNTP notification. Manually setting the clock clears it until the next sync.

### Relays

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/relays` | All relays with state and timer info |
| GET | `/relays/{id}/state` | One relay |
| POST | `/relays/{id}` | Set the custom name `{"customName": "Front Garden"}` (`null` or `""` clears it) |
| POST | `/relays/{id}/on` | Turn on manually; switches off after the manual on-time limit |
| POST | `/relays/{id}/off` | Turn off and cancel its timer |
| POST | `/relays/off` | Turn all relays off and cancel all timers |

Relay list response:
```json
[
  {
    "id": 1,
    "customName": "Front Garden",
    "isOn": true,
    "source": 3,
    "lastRunStart": 1707840000,
    "lastRunEnd": 0,
    "timerRemaining": 240
  }
]
```
`source`: `0` = none, `1` = scenario, `2` = timer, `3` = manual. `timerRemaining` (seconds) is present while a timer — including the manual failsafe — is running.

### Timers

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/timers` | Timer state per relay: `relayId`, `endTime`, `active`, `remaining` |
| POST | `/relays/{id}/timer` | Turn the relay on for `{"duration": 300}` seconds (1–86400) |
| DELETE | `/relays/{id}/timer` | Cancel the timer and turn the relay off |

Relay timers and the manual failsafe use elapsed milliseconds. Each timed output has an independent ESP32 one-shot timer that deactivates its GPIO even when the main loop is busy. The next loop check reconciles the logical state and publishes the change. If the cutoff cannot be armed, the output stays off. Changing the clock shifts the projected Unix `endTime` while `remaining` continues counting down in whole seconds, rounded up.

### Control priority

1. **Manual** (highest) — `/relays/{id}/on` and MQTT `ON`
2. **Timer** — `/relays/{id}/timer` and MQTT timer commands
3. **Scenario** (lowest)

Scenarios skip relays that are manually controlled or running a user timer. A manually switched-on relay stays on until turned off, or until the manual on-time limit switches it off as a failsafe against a forgotten valve.

### Scenarios

A scenario fires its actions when all its conditions hold (AND). By default it fires once when the conditions become true and re-arms when they become false; `repeatInterval` makes it re-fire while they stay true. Scenarios are evaluated every 5 seconds.

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/scenarios` | All scenarios, each with `id` and `lastRun` (Unix time or `null`) |
| POST | `/scenarios` | Add a scenario — returns `{"message": "ok", "id": "3"}` |
| POST | `/scenarios/{id}` | Replace a scenario (resets its `lastRun`) |
| DELETE | `/scenarios/{id}` | Delete a scenario |
| POST | `/scenarios/{id}/run` | Run its actions now, ignoring conditions and `isActive` |

Example:
```json
{
  "name": "Morning watering on weekdays",
  "isActive": true,
  "repeatInterval": 0,
  "conditions": [
    {"type": "time", "hour": 6, "minute": 30},
    {"type": "dayOfWeek", "days": [false, true, true, true, true, true, false]}
  ],
  "actions": [
    {"type": "relay", "relayId": 1, "state": "on", "duration": 600},
    {"type": "relay", "relayId": 2, "state": "on", "duration": 300}
  ]
}
```

- `name` (max 64 characters) and `isActive` (boolean) are required.
- `repeatInterval` (seconds, optional): `0` or omitted fires once per rising edge; `> 0` re-fires every interval while the conditions hold. For a relay action with `duration` ≥ the interval the relay stays on; with a shorter duration it pulses.
- 1–8 conditions and 1–8 actions per scenario; all scenarios together may take at most 16 KB of JSON.
- IDs are assigned by the device and are plain decimal strings (`"1"`, `"2"`, …); `"01"` or `" 1"` don't match.

**Conditions**

| Type | Fields | True when |
|------|--------|-----------|
| `time` | `hour`, `minute` | The current minute matches |
| `timeRange` | `startHour`, `startMinute`, `endHour`, `endMinute` | Inside the window (start inclusive, end exclusive; wraps past midnight if end < start) |
| `dayOfWeek` | `days` — 7 booleans `[Sun, Mon, … Sat]` | Today is selected |
| `sensorValue` | `sensorId` (module UID), `operator` (`gt`, `lt`, `eq`), `value` | The sensor reading compares true; false if the sensor can't be read |

**Actions**

| Type | Fields | Effect |
|------|--------|--------|
| `relay` | `relayId`, `state` (`on`/`off`), `duration` (seconds, required for `on`; kept but unused for `off`) | Turns the relay on with an auto-off timer (capped at 4 h), or off |
| `driver` | `uid`, `cmd` (0–255) | Sends the command byte to a registered driver module |
| `callUrl` | `url` (`http://` or `https://`, max 256), `method` (`GET`/`POST`), optional `headers` (`Key: Value` lines) and `body` (max 512 each) | Sends an HTTP request |
| `display` | `row0`–`row3`, `timeout` (seconds) | Shows the text on the LCD for `timeout` seconds (`0` does nothing) |

`callUrl` requests run on a background task so they never delay the controller: up to 8 queued jobs, 2 s connect / 3 s TLS handshake / 2.5 s response timeouts, HTTPS without certificate verification, response ignored. With `repeatInterval`, give a `display` action a `timeout` ≥ the interval so the text doesn't flicker.

### Modules

Modules are Arduino Nano-based I²C devices (addresses `0x08`–`0x77`). Each is a **sensor** (provides readings) or a **driver** (accepts command bytes). Scan the bus, then register a module by UID before using it.

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/modules` | Registered modules |
| POST | `/modules/scan` | Scan the I²C bus; returns discovered modules |
| POST | `/modules/{uid}/register` | Register a module from the last scan |
| POST | `/modules/{uid}` | Update `customName` (31 bytes), `unit` (4 bytes) and/or `publish` |
| DELETE | `/modules/{uid}` | Unregister |
| GET | `/modules/readings` | All registered sensors, e.g. `[{"uid":"A","value":22.5},{"uid":"B","value":null}]`. A failed sensor returns null. Drivers are skipped. |
| GET | `/modules/{uid}/reading` | Current reading `{"value": 22.5}` |
| POST | `/modules/{uid}/command` | Send `{"cmd": 1}` to a driver module |

Omitted fields keep their values. Set `customName` or `unit` to `null` to clear it. A scan returns one response and checks relay timers between I²C probes.

`/modules/{uid}/command` returns `404` if the UID isn't registered and `422` if the module isn't a driver or doesn't acknowledge. Set `publish: false` to keep a sensor's readings off MQTT.

Registered module:
```json
{
  "uid": "TEMP001ABC12",
  "role": "sensor",
  "type": "TMP",
  "version": 1,
  "addr": 8,
  "customName": "Soil Sensor",
  "unit": "C",
  "publish": true
}
```
Scan results have `addr`, `uid`, `role`, `type`, `version` and `registered`.

### MQTT

MQTT is off by default. A background task handles broker lookup and connection attempts. This example enables it with `POST /system/mqtt`.
```json
{
  "enabled": true,
  "server": "192.168.1.100",
  "port": 1883,
  "user": "mqttuser",
  "password": "mqttpassword"
}
```
All fields are optional; an omitted password keeps the stored one. The broker can be an IP or a hostname. Failed connection attempts back off from 15 s up to 5 minutes.

Topics are prefixed `dripdrop/<device-name>`.

**Published**

| Topic | Payload |
|-------|---------|
| `.../status` | `online` / `offline` (retained, LWT) |
| `.../relay/{id}/state` | `{"isOn", "source", "lastRunStart", "timerRemaining"}` — on every change and every 60 s (retained) |
| `.../system/state` | `{"uptime", "freeHeap", "wifi", "ntp", "relays"}` — every 60 s (retained) |
| `.../sensor/{uid}` | `{"device", "value", "type", "unit"}` — every 60 s for registered sensors with `publish` on (retained) |
| `.../event` | `{"app", "module", "level", "event", "details"}` — relay, timer, scenario, module and system events |

**Subscribed**

| Topic | Payload | Effect |
|-------|---------|--------|
| `.../relay/{id}/set` | `ON` / `OFF` | Manual on (with the on-time limit) / off |
| `.../timer/{id}/set` | `{"duration": 300}` / `ABORT` | Start / cancel a timer |

### Filesystem

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/fs/info` | `{"total", "used", "free"}` in bytes |
| GET | `/fs/list?path=<path>` | Recursive file listing (default `/`) |
| DELETE | `/fs/dir?path=<path>` | Recursively delete a directory |
| POST | `/fs/upload?path=<path>` | Upload one file (multipart form) |

### Config backup / restore

| Method | Endpoint | Description |
|--------|----------|-------------|
| GET | `/config/export` | `{"settings", "scenarios", "modules", "relayNames"}` — the contents of the config files (`null` if missing) |
| POST | `/config/import` | Write back the files present in the bundle, then reboot |

The export leaves out the WiFi and MQTT passwords. On import, a bundle without passwords keeps the device's current ones if it points at the same WiFi network, or the same MQTT broker and user.

The import limit is 32 KiB, including at most 16 KiB of stored scenario JSON. Omitted or `null` sections are skipped. Invalid bundles return HTTP 400 before replacement. Storage errors return HTTP 500. Valid sections are staged together. After `/import.ready` is written, a reboot resumes any unfinished replacements. If recovery fails, `configReady` stays false and automatic scenarios stay paused. Check the filesystem and reboot to retry.

### OTA updates

Firmware uploads, whole-filesystem uploads and self-updates return HTTP 409 while any relay is on. Wait for watering to finish before retrying.

**Push** — upload a binary (multipart form):

```bash
# Firmware (add -H "X-API-Key: ..." when API_AUTH_ENABLED)
curl -X POST http://dripdrop.local/api/v1/ota/upload -F "firmware=@build/firmware.bin"

# Entire LittleFS image (overwrites config — use with care)
curl -X POST http://dripdrop.local/api/v1/ota/upload-fs -F "fs=@build/littlefs.bin"
```

The device reboots after a successful upload.

**Self-update** — `POST /system/update` fetches `<UPDATE_BASE_URL>/manifest.json`:

```json
{
  "firmware": { "version": "4.8.0", "path": "firmware.bin" },
  "webapp": ["index.html.gz", "assets/index-abc123.js.gz"]
}
```

The manifest must fit within 8 KiB. For an update, the dashboard list must include `index.html` or `index.html.gz`. If `firmware.version` is newer than the running firmware, the device replaces `/webapp` with the listed files (fetched from `<UPDATE_BASE_URL>/webapp/<file>`), flashes the firmware and reboots. Otherwise it returns `{"status": "up-to-date", "current", "available"}`. Failures return `502`.

## Device Discovery

The device answers `{"type":"DISCOVER"}` UDP packets on port `DISCOVERY_PORT` (default `4210`) with an `ANNOUNCE`, and broadcasts an `ANNOUNCE` every 15 seconds:

```json
{ "type": "ANNOUNCE", "mac": "...", "hostname": "garden.local", "name": "garden", "ip": "...", "fw_version": "4.7.1" }
```

Discovery runs only while connected as a station and polls UDP at most once every 50 ms.

## Display

The optional LCD shows the firmware version, IP address (or the hostname in AP mode), date and time, and which relays are on. Scenario `display` actions can take it over temporarily. The firmware runs normally without a display.

## Troubleshooting

**Can't reach the device**
- Connect to the `DripDrop` access point and open `http://192.168.4.1` — it appears when no WiFi is configured or the network has been gone for 2 minutes.
- The mDNS name follows the device name: a device named `garden` is `garden.local`.

**Scenarios not running**
- Check `isActive` is `true`.
- Check the device time with `GET /system/time` and that `TIMEZONE_POSIX` matches your location.
- An enabled scenario can fire on the first matching check after boot. Further runs require a false-to-true transition or a configured `repeatInterval`.
- Relays that are manually on or running a user timer are skipped.

**Relay switches off by itself**
- The manual on-time limit (default 1 h) switches off manually started relays. Change it with `POST /system/relays`, or set it to `0` to disable.

**Relays not switching**
- Check `RELAY_ACTIVE_HIGH` matches your relay module and `RELAY_PINS` matches your wiring.

**Modules not found or not responding**
- Run `POST /modules/scan` and check the module appears with the expected `role`.
- Check I²C wiring (SDA/SCL/GND) and that each module has a unique address.
- A module must be registered before scenarios or the API can use it.

**LCD blank or garbled**
- Check `LCD_I2C_ADDR` (`0x27` for PCF8574T, `0x3F` for PCF8574AT) and adjust the contrast potentiometer.

**Device not discovered**
- Discovery is off while the device is in AP mode.
- Check that UDP broadcast on port `4210` isn't blocked.

**Serial debug output**
- Build with `-DDEBUG_ENABLED=1` in `platformio.ini` and connect at 115200 baud.

## License

MIT License
