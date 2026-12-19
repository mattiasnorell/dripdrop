#pragma once

#include <ArduinoJson.h>

enum class ImportResult { Invalid, Failed, Saved };
ImportResult importConfig(JsonDocument& doc);
bool recoverConfigImport();
