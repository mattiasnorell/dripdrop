# ESP32 verification

## Reproduce the measurements

Run these commands from the project root. `make build` uses the Compose `export` target to unpack the binaries and dashboard into `build/`. Set the dashboard repository in `.env` as described in the [build instructions](../README.md#building). These commands leave the device untouched.

```sh
pio test -e native
pio run -e esp32dev
wc -c .pio/build/esp32dev/firmware.bin
make build
wc -c build/firmware.bin build/littlefs.bin
```

The 4 MiB layout in `partitions.csv` has two 1,572,864-byte app slots and a 917,504-byte LittleFS partition. Compare each firmware image against **one** slot. Keep the image below 80% of a slot (1,258,291 bytes) to leave room for future updates.

| Local release build | Baseline `d11ff66` | After changes |
| --- | ---: | ---: |
| PlatformIO static RAM, bytes | 52,080 | 52,720 |
| PlatformIO flash estimate, bytes | 1,146,149 | 1,151,425 |
| Actual firmware image, bytes | 1,152,720 | 1,158,000 |
| OTA slot used by image | 73.3% | 73.6% |
| ESP32 `sizeof(Action)`, bytes | 144 | 24 |
| Native tests passed | 133 | 162 |

The image includes headers and padding. Build settings, toolchain versions and local configuration can affect these numbers. Static RAM grew by 640 bytes. A relay action now saves 120 bytes in the scenario vector. Other action types allocate their own payloads. Runtime heap usage depends on the configuration and traffic.

The Docker packaging check ran before the independent GPIO cutoff was added. Its 32 dashboard files totaled 333,218 bytes before filesystem overhead. All 32 matched the files unpacked from the image. A separate local packaging run used 333,169 bytes for the dashboard. The LittleFS image always occupies the entire partition. Keep space available for staging config files during restores.

At a simulated 1 ms loop interval, the UDP test counted 20 polls in 1,000 calls. This measures polling frequency. Actual allocation counts require heap tracing.

## Bench results

An ESP32-D0WD-V3 with the project partition table ran a temporary build with timestamps at GPIO writes and digital pin readback. The measurements cover controller outputs. Relay contacts, water flow and electrical timing would require external instruments.

- Before the independent cutoff, one two-second timer ran 186 ms late under HTTP traffic. A dashboard transfer after 90 API requests triggered a loop-task watchdog reboot.
- With the cutoff, a deliberately slow request held up the main loop for 1,681 ms. The one-second pulse lasted 1,000.030 ms. All four concurrent two-second pulses were within 1.31 ms of target. The 12-second pulse lasted 11,999.806 ms while the clock stepped forward and backward by an hour.
- On the corrected build, 210 API requests between two dashboard downloads completed without a reset. Timed two-second GPIO pulses during the three 70-request batches lasted 1,999.764 ms, 2,000.062 ms and 1,999.782 ms. The longest API response in the batches took 3.946 seconds. Across the run, the longest main-loop gap was 4.551 seconds. The GPIO cutoff runs on the ESP timer task, so logical state updates and MQTT notifications can follow the pin change when the main loop resumes.
- Minimum free heap was 152,240 bytes. The largest available block stayed at 110,580 bytes at all three checkpoints. Free stack minima were 4,012 bytes for the loop and 6,476 bytes for the network worker. A longer soak is needed to assess stability over days.
- Idle discovery polled 122 times over 5,971 loop calls on the instrumented board. No external I²C modules were detected during the scan test.

## On-device checks

Use a bench controller with disconnected valves and a backup of its settings. Add `#define DRIPDROP_DIAGNOSTICS 1` to `src/config_local.h` and rebuild. The following fields appear in `GET /api/v1/system/status`.

| Field | Meaning |
| --- | --- |
| `minFreeHeap` | Lowest free heap since boot, in bytes |
| `largestFreeBlock` | Largest currently allocatable block, in bytes |
| `loopStackMinBytes`, `workerStackMinBytes` | Minimum observed free stack per task. A missing worker reports zero. |
| `workerQueuePeak` | Highest sampled number of waiting jobs |
| `maxAcceptToApiMs` | Longest time from WebServer accepting a client to entering an authenticated API handler. Excludes TCP handshake and time waiting in the listen queue. |
| `maxApiHandlerMs` | Longest authenticated API handler including sending the response. Upload callbacks are excluded. |
| `maxJsonUs`, `maxJsonSendMs` | Peak time to size and serialize JSON in microseconds and to send the JSON response in milliseconds. |
| `maxLoopMs` | Longest observed interval between loop starts since boot |

1. Record idle values after WiFi and MQTT settle. Load a full scenario set, exercise URL and display actions, export settings and repeat. Check for declining free heap or shrinking contiguous blocks across repeated runs. Use heap tracing on comparable idle runs to check the target of 95% fewer discovery allocations.
2. Measure relay GPIO pulses with a logic analyzer. Start a short timer and change the system clock in both directions. Repeat with a manual failsafe, simultaneous timers, module scans and an unavailable broker. Target less than 100 ms of extra on-time under normal load. Record the worst delay separately under slow HTTP, MQTT and I²C traffic. Those synchronous operations can still delay the loop.
3. While a relay is active, verify that update requests return HTTP 409 and the timer still expires. With all outputs off, verify firmware-only OTA, dashboard loading, retained configuration and reconnection after reboot.
4. Export immediately after editing a scenario. Restore the bundle on a spare controller. Check password handling, relay names and module settings. Interrupt a restore during staging and after its commit marker. Check that reboot selects the previous or fully restored configuration and `configReady` is true.
5. Test a full filesystem on the spare controller. Confirm failed saves are visible, existing files remain readable and `scenarioSaveFailed` clears after space is freed and the save retries.
