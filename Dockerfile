# Build the dashboard in /webapp/dist. Docker can reuse the cached clone.
FROM node:20-alpine AS webapp

# Use a credential-free URL. Build arguments can appear in logs.
ARG WEBAPP_REPO
RUN apk add --no-cache git
RUN git clone "$WEBAPP_REPO" /webapp
WORKDIR /webapp
RUN npm install && npm run build

# Build both ESP32 binaries with the same partition table.
FROM python:3.12-slim AS firmware

RUN pip install --no-cache-dir platformio

WORKDIR /project

# Keep the toolchain cached across firmware source changes.
COPY platformio.ini partitions.csv ./
RUN pio pkg install -e esp32dev

COPY src/ ./src/

# Populate LittleFS only from the dashboard build. Local data/ stays on the host.
COPY --from=webapp /webapp/dist/ ./data/webapp/

# Pre-compress text assets (the device serves <file>.gz with
# Content-Encoding: gzip). gzip replaces each original, saving flash too.
RUN find data/webapp -type f \( -name '*.html' -o -name '*.js' -o -name '*.css' \
      -o -name '*.svg' -o -name '*.json' \) -exec gzip -9 -n {} +

# Package the same dashboard for full LittleFS flashes and file-by-file OTA.
RUN pio run -e esp32dev
RUN pio run -e esp32dev -t buildfs

# Compress both binaries and the standalone dashboard into one archive.
RUN tar -cf /artifacts.tar -C /project/.pio/build/esp32dev firmware.bin littlefs.bin \
                           -C /project/data webapp && gzip -9n /artifacts.tar

# Compose mounts ./build at /output. Clear stale dashboard files before extraction.
FROM busybox:musl AS export
COPY --from=firmware /artifacts.tar.gz /
CMD ["sh", "-ec", "rm -rf /output/webapp && tar -xzf /artifacts.tar.gz -C /output && echo 'Build complete. Artifacts in ./build/'"]

# Default target for docker build and local export. This image has no runtime.
FROM scratch AS artifacts
COPY --from=firmware /artifacts.tar.gz /
