#!/usr/bin/env bash
set -euo pipefail

# Load .env if present (same as Makefile's -include .env / export)
if [ -f .env ]; then
  set -a
  # shellcheck source=/dev/null
  source .env
  set +a
fi

DEVICE_IPS="${DEVICE_IPS:-192.168.0.86}"
# Optional API key for devices built with API_AUTH_ENABLED; the header is only
# sent when it is set.
API_KEY="${API_KEY:-}"
BUILD_DIR="build"

# Build
#mkdir -p "$BUILD_DIR"
#docker build --build-arg "WEBAPP_REPO=${WEBAPP_REPO}" -t dripdrop-build .
#docker run --rm -v "$(pwd)/build:/output" dripdrop-build sh -c "
#  rm -rf /output/webapp && mkdir -p /output/webapp &&
#  cp .pio/build/esp32dev/firmware.bin /output/firmware.bin &&
#  cp .pio/build/esp32dev/littlefs.bin /output/littlefs.bin &&
#  cp -r data/webapp/. /output/webapp/ &&
#  echo 'Build complete. Artifacts in ./build/'
#"

# OTA firmware: push firmware binary over WiFi (device reboots after this)
for ip in $DEVICE_IPS; do
  echo "Flashing firmware to $ip..."
  curl -X POST ${API_KEY:+-H "X-API-Key: $API_KEY"} "http://$ip/api/v1/ota/upload" \
    -F "firmware=@$BUILD_DIR/firmware.bin" \
    --progress-bar | cat
done

# Wait for every device to come back on the new firmware before touching the
# webapp: the new build serves the gzipped files the old firmware cannot.
sleep 5  # the device answers the upload, then reboots ~0.5 s later
for ip in $DEVICE_IPS; do
  echo "Waiting for $ip to come back..."
  for _ in $(seq 1 60); do
    curl -sf -o /dev/null --max-time 2 "http://$ip/api/v1/system/ping" && break
    sleep 2
  done
done

# OTA webapp: clear /webapp dir then upload individual files
for ip in $DEVICE_IPS; do
  echo "Clearing /webapp on $ip..."
  curl -s -X DELETE ${API_KEY:+-H "X-API-Key: $API_KEY"} "http://$ip/api/v1/fs/dir?path=/webapp"

  echo "Uploading webapp files to $ip..."
  find "$BUILD_DIR/webapp" -type f | while read -r file; do
    relpath="/webapp/${file#$BUILD_DIR/webapp/}"
    echo "  $relpath"
    curl -s -X POST ${API_KEY:+-H "X-API-Key: $API_KEY"} "http://$ip/api/v1/fs/upload?path=$relpath" -F "file=@$file"
  done
  echo "Done $ip"
done
