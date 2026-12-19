/**
 * DripDrop - Crash-safe file persistence implementation
 */

#include "storage.h"
#include "config.h"

static bool tmpPathFor(const char* path, char* out, size_t outLen)
{
  int n = snprintf(out, outLen, "%s.writing", path);
  return n > 0 && n < (int)outLen;
}

bool writeFileAtomic(const char* path, const std::function<size_t(File&)>& writer)
{
  if (LittleFS.exists(IMPORT_MARKER)) return false;
  char tmpPath[48];
  if (!tmpPathFor(path, tmpPath, sizeof(tmpPath)))
    return false;

  File f = LittleFS.open(tmpPath, "w");
  if (!f)
  {
    DEBUG_PRINTF("[FS] Failed to open %s for writing\n", tmpPath);
    return false;
  }
  size_t written = writer(f);
  f.close();

  // Verify what actually reached flash: a full disk only shows up at close.
  size_t onDisk = 0;
  if (written > 0)
  {
    File check = LittleFS.open(tmpPath, "r");
    if (check)
    {
      onDisk = check.size();
      check.close();
    }
  }
  if (written == 0 || onDisk != written)
  {
    // Write error or disk full: keep the old file, drop the partial one.
    DEBUG_PRINTF("[FS] Write to %s failed (%u/%u bytes)\n", tmpPath, (unsigned)onDisk, (unsigned)written);
    LittleFS.remove(tmpPath);
    return false;
  }

  if (!LittleFS.rename(tmpPath, path))
  {
    // LittleFS supports atomic replacement. Never delete the live file on error.
    LittleFS.remove(tmpPath);
    return false;
  }
  return true;
}

bool writeJsonAtomic(const char* path, JsonVariantConst doc)
{
  return writeFileAtomic(path, [doc](File& f) -> size_t {
    size_t expected = measureJson(doc);
    return serializeJson(doc, f) == expected ? expected : 0;
  });
}

void restoreInterruptedWrite(const char* path)
{
  char tmpPath[48];
  if (!tmpPathFor(path, tmpPath, sizeof(tmpPath))) return;
  if (LittleFS.exists(tmpPath)) LittleFS.remove(tmpPath);

  // Older firmware used .tmp for both unfinished and verified writes.
  // Only recover complete JSON when the original is missing.
  if (snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", path) >= (int)sizeof(tmpPath) ||
      !LittleFS.exists(tmpPath)) return;
  if (!LittleFS.exists(path)) {
    File f = LittleFS.open(tmpPath, "r");
    JsonDocument doc;
    auto err = deserializeJson(doc, f);
    f.close();
    if (!err && (doc.is<JsonObject>() || doc.is<JsonArray>())) {
      LittleFS.rename(tmpPath, path);
      return;
    }
    if (err == DeserializationError::NoMemory) return;
  }
  LittleFS.remove(tmpPath);
}
