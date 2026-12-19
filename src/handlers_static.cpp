/**
 * DripDrop - Static File & SPA Serving
 *
 * Serves the React dashboard from LittleFS with gzip support.
 * Falls back to the PROGMEM provisioning form if no index.html exists on LittleFS.
 */

#include "api_utils.h"
#include "AppHtml.h"
#include <LittleFS.h>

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
  // streamFile() adds Content-Encoding: gzip itself when the file name ends
  // in .gz; the content type comes from the uncompressed name.
  server.streamFile(f, getContentType(path));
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
