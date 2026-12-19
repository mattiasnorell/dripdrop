/**
 * DripDrop - Module Manager Implementation
 */

#include "modules.h"
#include "mqtt.h"
#include "storage.h"
#include <LittleFS.h>
#if defined(ESP32)
#include <esp_task_wdt.h>
#endif

ModuleManager Modules;

// Publish a module event whose details are {"uid", ["address"], "message"}.
// Built with ArduinoJson so an arbitrary uid (it comes from the URL) is escaped.
static void publishModuleEvent(const char *level, const char *event, const char *uid,
                               const char *message, int addr = -1)
{
  JsonDocument d;
  d["uid"] = uid;
  if (addr >= 0)
  {
    char a[5];
    snprintf(a, sizeof(a), "0x%02X", addr);
    d["address"] = a;
  }
  if (message)
    d["message"] = message;
  Mqtt.publishEventJson(level, event, d.as<JsonVariantConst>());
}

// ============================================================================
// Public API
// ============================================================================

void ModuleManager::begin()
{
  Wire.begin();
  Wire.setTimeOut(100); // 100 ms cap — prevents watchdog stalls from absent modules
  _discoveredCount = 0; // Clear any previous scan results
  DEBUG_PRINTLN(F("[MODULE] I2C bus initialized"));
  load();
}

uint8_t ModuleManager::scanModules()
{
  _discoveredCount = 0;

  for (uint8_t addr = I2C_ADDR_MIN; addr <= I2C_ADDR_MAX; addr++)
  {
    if (_discoveredCount >= MAX_MODULES)
      break;

    if (addr == LCD_I2C_ADDR)
      continue;

#if defined(ESP32)
    // A stuck bus makes every probe wait out the 100 ms Wire timeout; across
    // 112 addresses that exceeds the task watchdog.
    esp_task_wdt_reset();
#endif

    Descriptor desc;
    if (!scanAddress(addr, desc))
      continue;

    // Validate magic bytes — skip any non-DripDrop device on the bus
    if (memcmp(desc.magic, MODULE_MAGIC, 4) != 0)
    {
      DEBUG_PRINTF("[MODULE] 0x%02X: bad magic bytes, skipping\n", addr);
      continue;
    }

    // Force null-termination on string fields (defensive against malformed firmware)
    desc.type[3] = '\0';
    desc.uid[12] = '\0';

    DiscoveredModule &slot = _discovered[_discoveredCount++];
    slot.addr = addr;
    slot.desc = desc;

    uint8_t regIdx;
    slot.registered = findRegistered(desc.uid, regIdx);

    DEBUG_PRINTF("[MODULE] 0x%02X: found %s uid=%s %s\n",
                 addr, desc.type, desc.uid, slot.registered ? "(registered)" : "(unregistered)");
  }

  return _discoveredCount;
}

bool ModuleManager::registerModule(const char *uid)
{
  uint8_t discIdx;
  if (!findDiscovered(uid, discIdx))
  {
    DEBUG_PRINTF("[MODULE] registerModule: uid=%s not in last scan\n", uid);
    publishModuleEvent(LogLevel::WARNING, LogEvent::MODULE_REGISTRATION, uid, "not in last scan");
    return false;
  }

  uint8_t regIdx;
  if (findRegistered(uid, regIdx))
  {
    DEBUG_PRINTF("[MODULE] registerModule: uid=%s already registered\n", uid);
    publishModuleEvent(LogLevel::WARNING, LogEvent::MODULE_REGISTRATION, uid, "already registered");
    return false;
  }

  if (_registeredCount >= MAX_MODULES)
  {
    DEBUG_PRINTLN(F("[MODULE] registerModule: registered module list full"));
    publishModuleEvent(LogLevel::WARNING, LogEvent::MODULE_REGISTRATION, uid, "registered module list full");
    return false;
  }

  const Descriptor &desc = _discovered[discIdx].desc;
  RegisteredModule &m = _registered[_registeredCount++];

  strncpy(m.uid, desc.uid, sizeof(m.uid) - 1);
  m.uid[sizeof(m.uid) - 1] = '\0';
  m.role = desc.role;
  strncpy(m.type, desc.type, sizeof(m.type) - 1);
  m.type[sizeof(m.type) - 1] = '\0';
  m.version = desc.version;
  m.addr = _discovered[discIdx].addr;
  m.customName[0] = '\0';
  m.unit[0] = '\0';
  m.publish = true;  // new modules publish by default

  _discovered[discIdx].registered = true;

  save();
  DEBUG_PRINTF("[MODULE] Registered uid=%s addr=0x%02X\n", m.uid, m.addr);

  publishModuleEvent(LogLevel::INFO, LogEvent::MODULE_REGISTRATION, uid, "Module registered", m.addr);

  return true;
}

bool ModuleManager::removeModule(const char *uid)
{
  uint8_t idx;
  if (!findRegistered(uid, idx))
  {
    DEBUG_PRINTF("[MODULE] removeModule: uid=%s not found\n", uid);
    return false;
  }

  // Compact the array by shifting remaining entries down one slot
  for (uint8_t i = idx; i < _registeredCount - 1; i++)
  {
    _registered[i] = _registered[i + 1];
  }
  _registeredCount--;

  // Mirror removal in the discovered list so serializeScan() stays consistent
  for (uint8_t i = 0; i < _discoveredCount; i++)
  {
    if (strcmp(_discovered[i].desc.uid, uid) == 0)
    {
      _discovered[i].registered = false;
      break;
    }
  }

  save();
  DEBUG_PRINTF("[MODULE] Removed uid=%s\n", uid);

  publishModuleEvent(LogLevel::INFO, LogEvent::MODULE_REMOVED, uid, nullptr);

  return true;
}

bool ModuleManager::readModule(uint8_t addr, SensorResponse &out)
{
  Wire.beginTransmission(addr);
  Wire.write(CMD_GET_READING);
  if (Wire.endTransmission() != 0)
  {
    DEBUG_PRINTF("[MODULE] readModule: no ACK from 0x%02X\n", addr);
    return false;
  }

  uint8_t bytesRead = Wire.requestFrom(addr, (uint8_t)sizeof(SensorResponse));
  if (bytesRead != sizeof(SensorResponse))
  {
    DEBUG_PRINTF("[MODULE] readModule: short read from 0x%02X (%d/%d bytes)\n",
                 addr, bytesRead, (int)sizeof(SensorResponse));
    return false;
  }

  uint8_t buf[sizeof(SensorResponse)];
  for (uint8_t i = 0; i < sizeof(SensorResponse); i++)
  {
    buf[i] = (uint8_t)Wire.read();
  }
  memcpy(&out, buf, sizeof(SensorResponse));

  if (out.status != 0x00)
  {
    DEBUG_PRINTF("[MODULE] readModule: sensor error (status=0x%02X) from 0x%02X\n",
                 out.status, addr);
    return false;
  }

  return true;
}

uint8_t ModuleManager::addrForUid(const char *uid) const
{
  uint8_t idx;
  return findRegistered(uid, idx) ? _registered[idx].addr : 0;
}

bool ModuleManager::getRegistered(uint8_t index, ModuleInfo &out) const
{
  if (index >= _registeredCount) return false;

  const RegisteredModule &m = _registered[index];
  out.uid  = m.uid;
  out.role = m.role;
  out.addr = m.addr;
  out.type = m.type;
  out.unit = m.unit;
  out.publish = m.publish;
  return true;
}

void ModuleManager::serializeScan(String &out) const
{
  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();

  for (uint8_t i = 0; i < _discoveredCount; i++)
  {
    const DiscoveredModule &m = _discovered[i];
    JsonObject obj = arr.add<JsonObject>();
    obj["addr"] = m.addr;
    obj["uid"] = m.desc.uid;
    obj["role"] = (m.desc.role == ROLE_DRIVER) ? "driver" : "sensor";
    obj["type"] = m.desc.type;
    obj["version"] = m.desc.version;
    obj["registered"] = m.registered;
  }

  serializeJson(doc, out);
}

void ModuleManager::serializeRegistered(String &out) const
{
  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();

  for (uint8_t i = 0; i < _registeredCount; i++)
  {
    const RegisteredModule &m = _registered[i];
    JsonObject obj = arr.add<JsonObject>();
    obj["uid"] = m.uid;
    obj["role"] = (m.role == ROLE_DRIVER) ? "driver" : "sensor";
    obj["type"] = m.type;
    obj["version"] = m.version;
    obj["addr"] = m.addr;
    obj["customName"] = m.customName[0] ? (const char*)m.customName : (const char*)nullptr;
    obj["unit"] = m.unit[0] ? (const char*)m.unit : (const char*)nullptr;
    obj["publish"] = m.publish;
  }

  serializeJson(doc, out);
}

bool ModuleManager::setCustomName(const char* uid, const char* name, bool persist)
{
  uint8_t idx;
  if (!findRegistered(uid, idx)) return false;

  if (name && name[0] != '\0') {
    strlcpy(_registered[idx].customName, name, sizeof(_registered[idx].customName));
  } else {
    _registered[idx].customName[0] = '\0';
  }

  if (persist) save();
  return true;
}

bool ModuleManager::setUnit(const char* uid, const char* unit, bool persist)
{
  uint8_t idx;
  if (!findRegistered(uid, idx)) return false;

  if (unit && unit[0] != '\0') {
    strlcpy(_registered[idx].unit, unit, sizeof(_registered[idx].unit));
  } else {
    _registered[idx].unit[0] = '\0';
  }

  if (persist) save();
  return true;
}

bool ModuleManager::setPublish(const char* uid, bool enabled, bool persist)
{
  uint8_t idx;
  if (!findRegistered(uid, idx)) return false;

  _registered[idx].publish = enabled;

  if (persist) save();
  return true;
}

bool ModuleManager::commandModule(const char *uid, uint8_t cmd)
{
  uint8_t idx;
  if (!findRegistered(uid, idx) || _registered[idx].role != ROLE_DRIVER)
  {
    DEBUG_PRINTF("[MODULE] commandModule: uid=%s is not a registered driver\n", uid);
    return false;
  }
  const uint8_t addr = _registered[idx].addr;

  Wire.beginTransmission(addr);
  Wire.write(CMD_DO_ACTION);
  Wire.write(cmd);
  if (Wire.endTransmission() != 0)
  {
    DEBUG_PRINTF("[MODULE] commandModule: no ACK from 0x%02X\n", addr);
    return false;
  }

  return true;
}

// ============================================================================
// Private: Isolated scan logic
// ============================================================================

bool ModuleManager::scanAddress(uint8_t addr, Descriptor &desc)
{
  Wire.beginTransmission(addr);
  Wire.write(CMD_GET_DESCRIPTOR);
  if (Wire.endTransmission() != 0)
    return false; // No device at this address

  uint8_t bytesRead = Wire.requestFrom(addr, (uint8_t)sizeof(Descriptor));
  if (bytesRead != sizeof(Descriptor))
    return false;

  uint8_t buf[sizeof(Descriptor)];
  for (uint8_t i = 0; i < sizeof(Descriptor); i++)
  {
    buf[i] = (uint8_t)Wire.read();
  }
  memcpy(&desc, buf, sizeof(Descriptor));
  return true;
}

// ============================================================================
// Private: LittleFS persistence
// ============================================================================

void ModuleManager::load()
{
  _registeredCount = 0;

  File f = LittleFS.open(MODULES_FILE, "r");
  if (!f)
  {
    DEBUG_PRINTLN(F("[MODULE] modules.json not found, starting empty"));
    return;
  }

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, f);
  f.close();

  if (err)
  {
    DEBUG_PRINTF("[MODULE] modules.json parse error: %s\n", err.c_str());
    return;
  }

  JsonArray arr = doc.as<JsonArray>();
  for (JsonObject entry : arr)
  {
    if (_registeredCount >= MAX_MODULES)
      break;

    const char *uid = entry["uid"] | "";
    const char *type = entry["type"] | "";
    uint8_t role = entry["role"] | (uint8_t)ROLE_SENSOR;
    uint8_t version = entry["version"] | (uint8_t)0;
    uint8_t addr = entry["addr"] | (uint8_t)0;

    if (uid[0] == '\0' || addr == 0)
      continue;

    RegisteredModule &m = _registered[_registeredCount++];
    strncpy(m.uid, uid, sizeof(m.uid) - 1);
    m.uid[sizeof(m.uid) - 1] = '\0';
    m.role = role;
    strncpy(m.type, type, sizeof(m.type) - 1);
    m.type[sizeof(m.type) - 1] = '\0';
    m.version = version;
    m.addr = addr;
    strlcpy(m.customName, entry["customName"] | "", sizeof(m.customName));
    strlcpy(m.unit, entry["unit"] | "", sizeof(m.unit));
    m.publish = entry["publish"] | true;  // absent = publish (backward compat)
  }

  DEBUG_PRINTF("[MODULE] Loaded %d registered module(s)\n", _registeredCount);
}

void ModuleManager::save()
{
  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();

  for (uint8_t i = 0; i < _registeredCount; i++)
  {
    const RegisteredModule &m = _registered[i];
    JsonObject obj = arr.add<JsonObject>();
    obj["uid"] = m.uid;
    obj["role"] = m.role;
    obj["type"] = m.type;
    obj["version"] = m.version;
    obj["addr"] = m.addr;
    if (m.customName[0] != '\0') obj["customName"] = m.customName;
    if (m.unit[0] != '\0') obj["unit"] = m.unit;
    if (!m.publish) obj["publish"] = false;  // omit default (true) to keep file compact
  }

  if (!writeJsonAtomic(MODULES_FILE, doc.as<JsonVariantConst>()))
  {
    DEBUG_PRINTLN(F("[MODULE] Failed to save modules.json"));
    return;
  }

  DEBUG_PRINTF("[MODULE] Saved %d registered module(s)\n", _registeredCount);

  Mqtt.publishEventJson(LogLevel::INFO, LogEvent::MODULE_SAVE, doc.as<JsonVariantConst>());
}

// ============================================================================
// Private: Lookup helpers
// ============================================================================

bool ModuleManager::findRegistered(const char *uid, uint8_t &outIndex) const
{
  for (uint8_t i = 0; i < _registeredCount; i++)
  {
    if (strcmp(_registered[i].uid, uid) == 0)
    {
      outIndex = i;
      return true;
    }
  }
  return false;
}

bool ModuleManager::findDiscovered(const char *uid, uint8_t &outIndex) const
{
  for (uint8_t i = 0; i < _discoveredCount; i++)
  {
    if (strcmp(_discovered[i].desc.uid, uid) == 0)
    {
      outIndex = i;
      return true;
    }
  }
  return false;
}
