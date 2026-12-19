/**
 * DripDrop - Crash-safe file persistence implementation
 */

#include "storage.h"
#include "config.h"

static bool tmpPathFor(const char* path, char* out, size_t outLen)
{
  int n = snprintf(out, outLen, "%s.tmp", path);
  return n > 0 && n < (int)outLen;
}

bool writeFileAtomic(const char* path, const std::function<size_t(File&)>& writer)
{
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
    // Some VFS layers refuse to rename onto an existing file. Removing first
    // opens a short window; restoreInterruptedWrite() recovers from a power
    // cut inside it.
    LittleFS.remove(path);
    if (!LittleFS.rename(tmpPath, path))
    {
      DEBUG_PRINTF("[FS] Rename %s -> %s failed\n", tmpPath, path);
      return false;
    }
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
  if (!tmpPathFor(path, tmpPath, sizeof(tmpPath)) || !LittleFS.exists(tmpPath))
    return;

  if (LittleFS.exists(path))
  {
    // The original is intact, so the .tmp is an unfinished write.
    LittleFS.remove(tmpPath);
  }
  else
  {
    // A .tmp is only left without its original by the remove-then-rename
    // fallback, which runs after the .tmp was verified complete.
    DEBUG_PRINTF("[FS] Restoring %s from %s\n", path, tmpPath);
    LittleFS.rename(tmpPath, path);
  }
}
