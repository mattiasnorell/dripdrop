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

# One deployment path for Make and standalone use. Build only once.
ota-firmware ota-fs ota-webapp ota: build
	./ota.sh --built $@

wait-online:
	./ota.sh --built $@

# First-time USB flash: firmware only
flash:
	$(PIO) run -e esp32dev -t upload

# First-time USB flash: firmware + LittleFS (use only on a fresh device with no config)
flash-all: build
	$(PIO) run -e esp32dev -t upload
	@set -e; stage=$$(mktemp -d); trap 'rm -rf "$$stage"' EXIT; \
	  cp -R "$(BUILD_DIR)/webapp" "$$stage/webapp"; \
	  PLATFORMIO_DATA_DIR="$$stage" $(PIO) run -e esp32dev -t uploadfs

# Report firmware flash/RAM usage (and per-symbol breakdown via -v)
size:
	$(PIO) run -e esp32dev -t size

clean:
	rm -rf $(BUILD_DIR)
