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

# Build once per deployment. --built prevents ota.sh from invoking Make again.
ota-firmware ota-fs ota-webapp ota: build
	./ota.sh --built $@

wait-online:
	./ota.sh --built $@

# Local PlatformIO upload over USB. Leave LittleFS intact.
flash:
	$(PIO) run -e esp32dev -t upload

# Flash local firmware and rebuild LittleFS from the Docker dashboard only.
# This replaces all device settings.
flash-all: build
	$(PIO) run -e esp32dev -t upload
	@set -e; stage=$$(mktemp -d); trap 'rm -rf "$$stage"' EXIT; \
	  cp -R "$(BUILD_DIR)/webapp" "$$stage/webapp"; \
	  PLATFORMIO_DATA_DIR="$$stage" $(PIO) run -e esp32dev -t uploadfs

# Report local firmware flash and RAM usage.
size:
	$(PIO) run -e esp32dev -t size

clean:
	rm -rf $(BUILD_DIR)
