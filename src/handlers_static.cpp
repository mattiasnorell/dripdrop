/**
 * DripDrop - Static File & SPA Serving
 *
 * Serves the React dashboard from LittleFS with gzip support.
 * Falls back to the PROGMEM provisioning form if no index.html exists on LittleFS.
 */

#include "api_utils.h"
#include "AppHtml.h"
#include <LittleFS.h>
#include <esp_task_wdt.h>
#include <lwip/sockets.h>
#include "timers.h"

static const char* getContentType(const String& path) {
  if (path.endsWith(".html")) return "text/html";
  if (path.endsWith(".css"))  return "text/css";
  if (path.endsWith(".js"))   return "application/javascript";
  if (path.endsWith(".json")) return "application/json";
  if (path.endsWith(".svg"))  return "image/svg+xml";
  if (path.endsWith(".png"))  return "image/png";
  if (path.endsWith(".ico"))  return "image/x-icon";
  if (path.endsWith(".woff2")) return "font/woff2";
  return "application/octet-stream";
}

static constexpr const char* WEBAPP_DIR = "/webapp";

// WiFiClient::write can wait ten seconds for one full send buffer. Use the
// connected socket in nonblocking mode and service timers between writes.
static bool streamAsset(File& file) {
  WiFiClient client = server.client();
  int fd = client.fd();
  if (fd < 0) return false;
  uint8_t buf[1360];
  size_t remaining = file.size();
  uint32_t lastProgress = millis();
  while (remaining) {
    const size_t n = file.read(buf, min(remaining, sizeof(buf)));
    if (!n) return false;
    size_t offset = 0;
    while (offset < n) {
      Timers.check(millis());
      esp_task_wdt_reset();
      const int sent = send(fd, buf + offset, n - offset, MSG_DONTWAIT);
      if (sent > 0) {
        offset += sent;
        lastProgress = millis();
      } else if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) &&
                 uint32_t(millis() - lastProgress) < 5000) {
        delay(2);
      } else {
        return false;
      }
    }
    remaining -= n;
  }
  return true;
}

// Open a regular file (not a directory); returns a falsy File otherwise.
// A single open() instead of exists() + open(): exists() opens the file too.
static File openFile(const String& fsPath) {
  File f = LittleFS.open(fsPath, "r");
  if (f && f.isDirectory()) return File();
  return f;
}

// Serve path (the request URI) from WEBAPP_DIR on LittleFS, preferring a
// pre-compressed "<file>.gz" (the build gzips the webapp). Returns true if the
// file was sent.
static bool serveFile(const String& path) {
  const String fsPath = String(WEBAPP_DIR) + path;
  File f = openFile(fsPath + ".gz");
  if (!f) f = openFile(fsPath);
  if (!f) return false;

  // Hashed asset names change on every build, so everything but index.html
  // can be cached forever.
  server.sendHeader("Cache-Control",
    path == "/index.html" ? "no-cache" : "public, max-age=31536000, immutable");
  if (String(f.name()).endsWith(".gz") && !path.endsWith(".gz"))
    server.sendHeader("Content-Encoding", "gzip");
  server.setContentLength(f.size());
  server.send(200, getContentType(path), "");
  if (!streamAsset(f)) server.client().stop();
  f.close();
  return true;
}

// GET / — try LittleFS index.html, fall back to PROGMEM provisioning form
void handleRoot() {
  sendCorsHeaders();
  if (!serveFile("/index.html")) {
    server.send_P(200, "text/html", APP_HTML);
  }
}

// Registered as server.onNotFound() — serves assets and SPA fallback
void handleStaticFile() {
  sendCorsHeaders();
  if (server.method() == HTTP_OPTIONS) {
    server.send(204);
    return;
  }

  String path = server.uri();
  // Only files under WEBAPP_DIR are public; "/../settings.json" must not
  // reach the config files (they hold the WiFi/MQTT passwords).
  if (path.indexOf("..") >= 0) {
    sendJsonError(404, "Not Found");
    return;
  }
  if (serveFile(path)) return;

  // Known asset extensions that don't exist → 404 (not a SPA route)
  if (path.startsWith("/assets/") ||
      path.endsWith(".js")    || path.endsWith(".css")   ||
      path.endsWith(".png")   || path.endsWith(".ico")   ||
      path.endsWith(".svg")   || path.endsWith(".woff2")) {
    sendJsonError(404, "Not Found");
    return;
  }

  // SPA fallback: serve index.html so the client router handles the path
  if (serveFile("/index.html")) return;

  // No index.html yet (uploadfs not run) → PROGMEM fallback
  server.send_P(200, "text/html", APP_HTML);
}
