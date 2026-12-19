// Firmware and filesystem uploads share the same WebServer lifecycle.
#include <Update.h>
#include <LittleFS.h>
#include <esp_task_wdt.h>
#include "api_utils.h"
#include "relays.h"
#include "scenarios.h"
#include "timers.h"

namespace {
enum class UploadState { Empty, Busy, Writing, Failed, Done };
UploadState state = UploadState::Empty;

void finishWriting(bool filesystem, bool success) {
  if (!success) {
    if (Update.isRunning()) Update.abort();
    if (filesystem) LittleFS.begin(false);
  }
  esp_task_wdt_add(nullptr);
  state = success ? UploadState::Done : UploadState::Failed;
}

void uploadImage(bool filesystem) {
  if (!isApiAuthorized()) return;
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    if (Relays.getActiveCount()) {
      state = UploadState::Busy;
      return;
    }
    if (!Scenarios.flush()) {
      state = UploadState::Failed;
      return;
    }
    esp_task_wdt_delete(nullptr);
    if (filesystem) LittleFS.end();
    state = UploadState::Writing;
    if (!Update.begin(UPDATE_SIZE_UNKNOWN, filesystem ? U_SPIFFS : U_FLASH))
      finishWriting(filesystem, false);
    return;
  }
  if (state == UploadState::Busy) {
    // The server still drains the rejected multipart request.
    Timers.check(millis());
    esp_task_wdt_reset();
  }
  if (state != UploadState::Writing) return;
  if (upload.status == UPLOAD_FILE_WRITE) {
    if (Update.write(upload.buf, upload.currentSize) != upload.currentSize)
      finishWriting(filesystem, false);
  } else if (upload.status == UPLOAD_FILE_END) {
    finishWriting(filesystem, Update.end(true));
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    finishWriting(filesystem, false);
    state = UploadState::Empty;
  }
}
}

void handleOtaUpload() { uploadImage(false); }
void handleOtaFsUpload() { uploadImage(true); }

void handleOtaUploadComplete() {
  const UploadState result = state;
  state = UploadState::Empty;
  if (result == UploadState::Busy) {
    sendJsonError(409, "Stop irrigation before updating");
  } else if (result != UploadState::Done) {
    sendJsonError(500, "Update failed");
  } else {
    sendJsonResponse(200, "ok");
    server.client().stop();
    delay(500);
    ESP.restart();
  }
}
