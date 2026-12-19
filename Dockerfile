# Stage 1: Build the React dashboard
FROM node:20-alpine AS webapp

ARG WEBAPP_REPO
RUN apk add --no-cache git
RUN git clone "$WEBAPP_REPO" /webapp
WORKDIR /webapp
RUN npm install && npm run build
# Output expected at /webapp/dist (standard Vite default)

# Stage 2: Build ESP32 firmware + LittleFS image
FROM python:3.12-slim AS firmware

RUN pip install --no-cache-dir platformio

WORKDIR /project

# Layer-cache friendly: install toolchain before copying source
COPY platformio.ini partitions.csv ./
RUN pio pkg install -e esp32dev

COPY src/ ./src/

# Overlay React build output into data/webapp/ for LittleFS packaging
COPY --from=webapp /webapp/dist/ ./data/webapp/

# Pre-compress text assets (the device serves <file>.gz with
# Content-Encoding: gzip). gzip replaces each original, saving flash too.
RUN find data/webapp -type f \( -name '*.html' -o -name '*.js' -o -name '*.css' \
      -o -name '*.svg' -o -name '*.json' \) -exec gzip -9 -n {} +

# Build firmware binary
RUN pio run -e esp32dev

# Build LittleFS image
RUN pio run -e esp32dev -t buildfs

# Compress the binaries (including unused LittleFS space) for export.
RUN tar -cf /artifacts.tar -C /project/.pio/build/esp32dev firmware.bin littlefs.bin \
                           -C /project/data webapp && gzip -9n /artifacts.tar

# Compose runs this stage to unpack the archive into the host bind mount.
FROM busybox:musl AS export
COPY --from=firmware /artifacts.tar.gz /
CMD ["sh", "-ec", "rm -rf /output/webapp && tar -xzf /artifacts.tar.gz -C /output && echo 'Build complete. Artifacts in ./build/'"]

# Plain docker builds only need the archive.
FROM scratch AS artifacts
COPY --from=firmware /artifacts.tar.gz /
