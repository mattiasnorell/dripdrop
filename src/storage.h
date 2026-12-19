/**
 * DripDrop - Crash-safe file persistence
 */

#ifndef DRIPDROP_STORAGE_H
#define DRIPDROP_STORAGE_H

#include <ArduinoJson.h>
#include <LittleFS.h>
#include <functional>

/**
 * Write `path` on LittleFS without ever leaving a truncated file.
 *
 * Opening the real file with "w" truncates it first, so a power cut mid-write
 * would lose its old content. Instead `writer` fills "<path>.tmp", which is then
 * renamed over the original (rename is atomic on LittleFS).
 *
 * The VFS buffers small writes and only hits flash on close, where errors are
 * not reported, so the closed .tmp file's size is checked against what
 * `writer` wrote before it replaces the original.
 *
 * @param writer Writes the content; returns the number of bytes written, or 0
 *               on a write error.
 * @return true if the new content is in place (the old file is kept otherwise).
 */
bool writeFileAtomic(const char* path, const std::function<size_t(File&)>& writer);

/**
 * writeFileAtomic() for a JSON document.
 */
bool writeJsonAtomic(const char* path, JsonVariantConst doc);

/**
 * Finish a write that a power cut interrupted. Call at boot for each file
 * written with writeFileAtomic(), before reading it. If `path` is missing but
 * "<path>.tmp" exists (the rename fallback had removed the original), the
 * .tmp file is complete and is renamed into place; a leftover .tmp next to an
 * existing file is an unfinished write and is deleted.
 */
void restoreInterruptedWrite(const char* path);

#endif // DRIPDROP_STORAGE_H
