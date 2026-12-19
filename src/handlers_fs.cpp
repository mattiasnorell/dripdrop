/**
 * DripDrop - Filesystem Upload Handler
 *
 * POST   /fs/upload?path=<path>  — uploads a single file to LittleFS.
 * DELETE /fs/dir?path=<path>     — recursively deletes a directory.
 * Used by the Makefile ota-webapp target to update webapp files without
 * touching config files (settings.json, scenarios.json, etc.).
 */

#include "api_utils.h"
#include "config.h"
#include "timers.h"
#include <esp_task_wdt.h>
#include <LittleFS.h>
#include <esp_littlefs.h>

static File fsUploadFile;
static bool fsUploadOk = false;
static const char* uploadStage = "/upload.writing";

void handleFsUploadComplete() {
  if (fsUploadOk) sendJsonResponse(200, "uploaded");
  else sendJsonError(500, "File upload failed");
  fsUploadOk = false;
}

void mkdirRecursive(const String& path) {
  for (int i = 1; i <= (int)path.length(); i++) {
    if (path[i] == '/' || i == (int)path.length()) {
      String seg = path.substring(0, i);
      if (seg.length() > 1 && !LittleFS.exists(seg)) {
        LittleFS.mkdir(seg);
      }
    }
  }
}

void removeDirRecursive(const String& dirPath) {
  File dir = LittleFS.open(dirPath);
  if (!dir || !dir.isDirectory()) return;
  File entry;
  while ((entry = dir.openNextFile())) {
    String entryPath = dirPath + "/" + entry.name();
    if (entry.isDirectory()) {
      entry.close();
      removeDirRecursive(entryPath);
      LittleFS.rmdir(entryPath);
    } else {
      entry.close();
      LittleFS.remove(entryPath);
    }
  }
  dir.close();
}

void handleFsDirDelete() {
  String path = server.arg("path");
  if (path.isEmpty() || path == "/") {
    sendJsonError(400, "Invalid path");
    return;
  }
  if (!path.startsWith("/")) path = "/" + path;
  removeDirRecursive(path);
  LittleFS.rmdir(path);
  sendJsonResponse(200, "deleted");
}

static void listDirRecursive(const String& dirPath, JsonArray files) {
  File dir = LittleFS.open(dirPath);
  if (!dir || !dir.isDirectory()) return;
  File entry;
  while ((entry = dir.openNextFile())) {
    String entryPath = dirPath + (dirPath.endsWith("/") ? "" : "/") + entry.name();
    if (entry.isDirectory()) {
      entry.close();
      listDirRecursive(entryPath, files);
    } else {
      JsonObject obj = files.add<JsonObject>();
      obj["path"] = entryPath;
      obj["size"] = (unsigned int)entry.size();
      entry.close();
    }
  }
  dir.close();
}

void handleFsInfo() {
  JsonDocument doc;
  // Both Arduino accessors traverse the filesystem. Read the pair once.
  size_t total, used;
  if (esp_littlefs_info("spiffs", &total, &used) != ESP_OK || used > total) {
    sendJsonError(500, "Cannot read filesystem usage");
    return;
  }
  doc["total"] = total;
  doc["used"] = used;
  doc["free"] = total - used;
  sendJson(doc);
}

void handleFsList() {
  String path = server.arg("path");
  if (path.isEmpty()) path = "/";
  if (!path.startsWith("/")) path = "/" + path;
  JsonDocument doc;
  doc["path"] = path;
  JsonArray files = doc["files"].to<JsonArray>();
  listDirRecursive(path, files);
  sendJson(doc);
}

void handleFsUpload() {
  if (!isApiAuthorized()) return;

  Timers.check(millis());
  esp_task_wdt_reset();
  HTTPUpload& upload = server.upload();

  // Resolved once at UPLOAD_FILE_START; this callback runs for every chunk.
  static String path;

  if (upload.status == UPLOAD_FILE_START) {
    path = server.arg("path");
    if (path.isEmpty()) path = "/" + upload.filename;
    if (!path.startsWith("/")) path = "/" + path;

    String dir = path.substring(0, path.lastIndexOf('/'));
    if (dir.length() > 1) mkdirRecursive(dir);
    fsUploadOk = false;
    fsUploadFile = LittleFS.open(uploadStage, "w");
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (fsUploadFile && fsUploadFile.write(upload.buf, upload.currentSize) != upload.currentSize)
      fsUploadFile.close();
  } else if (upload.status == UPLOAD_FILE_END || upload.status == UPLOAD_FILE_ABORTED) {
    if (fsUploadFile) {
      fsUploadFile.close();
      File check = LittleFS.open(uploadStage, "r");
      bool complete = upload.status == UPLOAD_FILE_END && check && check.size() == upload.totalSize;
      check.close();
      fsUploadOk = complete && LittleFS.rename(uploadStage, path);
    }
    if (!fsUploadOk) LittleFS.remove(uploadStage);
    path = String();
  }
}
