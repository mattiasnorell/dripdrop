-include .env
export

DEVICE_IPS ?= 192.168.0.86
BUILD_DIR   = build
PIO        ?= $(shell command -v pio 2>/dev/null || echo ~/.platformio/penv/bin/pio)

# Optional API key (from .env) for devices built with API_AUTH_ENABLED. The
# recipes send the X-API-Key header only when it is set.
API_KEY    ?=

.PHONY: build ota-firmware ota-fs ota-webapp ota wait-online flash flash-all size clean

build:
	@mkdir -p $(BUILD_DIR)
	docker compose run --rm --build build

# OTA: push firmware binary over WiFi
ota-firmware: build
	@for ip in $(DEVICE_IPS); do \
	  echo "Flashing firmware to $$ip..."; \
	  curl -X POST $${API_KEY:+-H "X-API-Key: $$API_KEY"} "http://$$ip/api/v1/ota/upload" \
	    -F "firmware=@$(BUILD_DIR)/firmware.bin" \
	    --progress-bar | cat; \
	done

# OTA: replace the whole LittleFS image over WiFi (wipes config files too)
ota-fs: build
	@for ip in $(DEVICE_IPS); do \
	  echo "Uploading filesystem to $$ip..."; \
	  curl -X POST $${API_KEY:+-H "X-API-Key: $$API_KEY"} "http://$$ip/api/v1/ota/upload-fs" \
	    -F "fs=@$(BUILD_DIR)/littlefs.bin" \
	    --progress-bar | cat; \
	done

# OTA: clear /webapp dir then upload individual files (preserves config files on the device)
ota-webapp: build
	@for ip in $(DEVICE_IPS); do \
	  echo "Clearing /webapp on $$ip..."; \
	  curl -s -X DELETE $${API_KEY:+-H "X-API-Key: $$API_KEY"} "http://$$ip/api/v1/fs/dir?path=/webapp"; \
	  echo "Uploading webapp files to $$ip..."; \
	  find $(BUILD_DIR)/webapp -type f | while read file; do \
	    relpath="/webapp/$${file#$(BUILD_DIR)/webapp/}"; \
	    echo "  $$relpath"; \
	    curl -s -X POST $${API_KEY:+-H "X-API-Key: $$API_KEY"} "http://$$ip/api/v1/fs/upload?path=$$relpath" \
	      -F "file=@$$file"; \
	  done; \
	  echo "Done $$ip"; \
	done

# Wait until every device answers again (after a firmware flash reboots it)
wait-online:
	@sleep 5  # the device answers the upload, then reboots ~0.5 s later
	@for ip in $(DEVICE_IPS); do \
	  echo "Waiting for $$ip to come back..."; \
	  for i in $$(seq 1 60); do \
	    curl -sf -o /dev/null --max-time 2 "http://$$ip/api/v1/system/ping" && break; \
	    sleep 2; \
	  done; \
	done

# Full OTA: firmware first (the new build serves the gzipped webapp the old
# firmware cannot), wait for the reboot, then the webapp. Runs in this order
# because make builds prerequisites left to right; don't use -j here.
ota: ota-firmware wait-online ota-webapp

# First-time USB flash: firmware only
flash: build
	$(PIO) run -e esp32dev -t upload

# First-time USB flash: firmware + LittleFS (use only on a fresh device with no config)
flash-all: build
	$(PIO) run -e esp32dev -t upload
	$(PIO) run -e esp32dev -t uploadfs

# Report firmware flash/RAM usage (and per-symbol breakdown via -v)
size:
	$(PIO) run -e esp32dev -t size

clean:
	rm -rf $(BUILD_DIR)
