/**
 * DripDrop - Scenario Manager Implementation
 */

#include "scenarios.h"
#include "relays.h"
#include "mqtt.h"
#include "storage.h"
#include <LittleFS.h>

// Condition evaluation lives in scenario_eval.cpp; action execution lives in
// scenario_actions.cpp. All are ScenarioManager members declared in scenarios.h.

ScenarioManager Scenarios;

// Parse a scenario ID string: plain decimal "1".."65535", no sign, spaces or
// leading zeros (so "01" or " 1" don't alias "1"). Returns 0 if it is not one.
static uint16_t parseId(const char *s)
{
  if (!s || s[0] < '1' || s[0] > '9')
    return 0;
  uint32_t v = 0;
  for (; *s; s++)
  {
    if (*s < '0' || *s > '9')
      return 0;
    v = v * 10 + (*s - '0');
    if (v > UINT16_MAX)
      return 0;
  }
  return (uint16_t)v;
}

// =============================================================================
// Initialization & storage
// =============================================================================

void ScenarioManager::begin()
{
  _scenarios.clear();
  _dirty = _saveFailed = false;
  load();

  DEBUG_SCENARIO("Loaded %d scenarios\n", count());
}

static uint16_t persistedId(JsonObjectConst obj)
{
  return obj[SKey::ID].is<const char *>() ? parseId(obj[SKey::ID])
       : obj[SKey::ID].is<uint16_t>() ? obj[SKey::ID].as<uint16_t>() : 0;
}

bool ScenarioManager::validImport(JsonArrayConst entries) const
{
  if (entries.isNull() || entries.size() > MAX_SCENARIOS ||
      measureJson(entries) > SCENARIOS_MAX_JSON_BYTES) return false;
  uint16_t ids[MAX_SCENARIOS];
  size_t n = 0, bytes = 2;
  for (JsonObjectConst obj : entries) {
    Scenario s;
    s.id = persistedId(obj);
    if (!s.id || parse(obj, s) || !measure(s)) return false;
    for (size_t i = 0; i < n; ++i)
      if (ids[i] == s.id) return false;
    bytes += s.jsonSize + (n ? 1 : 0);
    if (bytes > SCENARIOS_MAX_JSON_BYTES) return false;
    ids[n++] = s.id;
  }
  return true;
}

static int nextToken(File &file)
{
  int c;
  do { c = file.read(); } while (c == ' ' || c == '\n' || c == '\r' || c == '\t');
  return c;
}

// ArduinoJson stops after a closing object brace. Keep only one parsed object
// alongside the typed scenarios, including when loading a full configuration.
void ScenarioManager::load()
{
  File file = LittleFS.open(SCENARIOS_FILE, "r");
  if (!file || file.size() > SCENARIOS_MAX_JSON_BYTES || nextToken(file) != '[') return;
  int token = nextToken(file);
  if (token == ']') return;
  while (token == '{') {
    struct ObjectReader {
      File &file;
      bool first;
      int read() {
        if (!first) return file.read();
        first = false;
        return '{';
      }
      size_t readBytes(char *buf, size_t len) { return file.readBytes(buf, len); }
    } input{file, true};
    JsonDocument doc;
    if (deserializeJson(doc, input)) break;
    JsonObjectConst obj = doc.as<JsonObjectConst>();
    Scenario s;
    s.id = persistedId(obj);
    if (s.id && indexOfId(s.id) < 0 && !parse(obj, s)) {
      if (_scenarios.size() >= MAX_SCENARIOS || !measure(s) ||
          totalJsonSize(-1, s.jsonSize) > SCENARIOS_MAX_JSON_BYTES) break;
      _scenarios.push_back(std::move(s));
    }
    token = nextToken(file);
    if (token == ']' && nextToken(file) == -1) return;
    if (token != ',') break;
    token = nextToken(file);
  }
  _scenarios.clear(); // never run a prefix of a truncated file
}

void ScenarioManager::save()
{
  bool ok = writeFileAtomic(SCENARIOS_FILE, [this](File &f) -> size_t {
    // One scenario at a time, so the whole set never sits in RAM as JSON.
    size_t total = 0;
    if (f.write(static_cast<uint8_t>('[')) != 1)
      return 0;
    total++;
    for (size_t i = 0; i < _scenarios.size(); i++)
    {
      JsonDocument doc;
      toJson(_scenarios[i], doc.to<JsonObject>(), false);
      if (doc.overflowed()) return 0;
      if (i > 0)
      {
        if (f.write(static_cast<uint8_t>(',')) != 1)
          return 0;
        total++;
      }
      size_t expected = measureJson(doc);
      if (serializeJson(doc, f) != expected)
        return 0;
      total += expected;
    }
    if (f.write(static_cast<uint8_t>(']')) != 1)
      return 0;
    return total + 1;
  });

  _saveFailed = !ok;
  if (!ok)
  {
    // Old file is intact; try again after another debounce period.
    DEBUG_SCENARIO("Save failed, will retry\n");
    _dirtyTime = millis();
    return;
  }
  _dirty = false;
  DEBUG_SCENARIO("Saved %d scenarios to LittleFS\n", count());
}

bool ScenarioManager::flush()
{
  if (_dirty) save();
  return !_dirty;
}

void ScenarioManager::markDirty()
{
  _dirty = true;
  _dirtyTime = millis();
}

void ScenarioManager::maybeSave(unsigned long now)
{
  if (_dirty && now - _dirtyTime >= SCENARIO_SAVE_DEBOUNCE_MS)
  {
    save();
  }
}

// =============================================================================
// Size accounting

size_t ScenarioManager::totalJsonSize(int replaced, size_t replacementSize) const
{
  size_t n = _scenarios.size() + (replaced < 0 ? 1 : 0);
  size_t total = 2 + (n > 1 ? n - 1 : 0);  // brackets + commas
  for (size_t i = 0; i < _scenarios.size(); i++)
  {
    total += ((int)i == replaced) ? replacementSize : _scenarios[i].jsonSize;
  }
  if (replaced < 0)
    total += replacementSize;
  return total;
}

// =============================================================================
// CRUD Operations
// =============================================================================

uint16_t ScenarioManager::nextId() const
{
  uint16_t maxId = 0;
  for (const Scenario &s : _scenarios)
  {
    if (s.id > maxId)
      maxId = s.id;
  }
  if (maxId < UINT16_MAX)
    return maxId + 1;

  // Max ID taken (only via an imported/hand-edited file): use the lowest free
  // one. With at most MAX_SCENARIOS entries there always is one.
  uint16_t id = 1;
  while (indexOfId(id) >= 0)
    id++;
  return id;
}

int ScenarioManager::indexOfId(uint16_t id) const
{
  for (size_t i = 0; i < _scenarios.size(); i++)
  {
    if (_scenarios[i].id == id)
      return i;
  }
  return -1;
}

int ScenarioManager::findIndex(const char *id) const
{
  uint16_t n = parseId(id);
  return n == 0 ? -1 : indexOfId(n);
}

const char *ScenarioManager::add(JsonObjectConst input, String &outId)
{
  if (_scenarios.size() >= MAX_SCENARIOS)
  {
    return "Maximum number of scenarios reached";
  }

  Scenario s;
  const char *err = parse(input, s);
  if (err)
    return err;

  s.id = nextId();
  if (!measure(s)) return "Insufficient memory";
  if (totalJsonSize(-1, s.jsonSize) > SCENARIOS_MAX_JSON_BYTES)
  {
    return "Scenario storage is full";
  }

  outId = String(s.id);
  DEBUG_SCENARIO("Added scenario '%s' (id=%u)\n", s.name.c_str(), s.id);
  _scenarios.push_back(std::move(s));
  markDirty();
  return nullptr;
}

const char *ScenarioManager::update(const char *id, JsonObjectConst input)
{
  int idx = findIndex(id);
  if (idx < 0)
    return "Scenario not found";

  Scenario s;
  const char *err = parse(input, s);
  if (err)
    return err;

  s.id = _scenarios[idx].id;
  if (!measure(s)) return "Insufficient memory";
  if (totalJsonSize(idx, s.jsonSize) > SCENARIOS_MAX_JSON_BYTES)
  {
    return "Scenario storage is full";
  }

  // Replacing the entry also resets its runtime state (fired/lastRun), since
  // the conditions may have changed.
  _scenarios[idx] = std::move(s);
  markDirty();

  DEBUG_SCENARIO("Updated scenario id=%s\n", id);
  return nullptr;
}

bool ScenarioManager::remove(const char *id)
{
  int idx = findIndex(id);
  if (idx < 0)
    return false;

  _scenarios.erase(_scenarios.begin() + idx);
  markDirty();

  DEBUG_SCENARIO("Removed scenario id=%s\n", id);
  return true;
}

// =============================================================================
// Evaluation
// =============================================================================

void ScenarioManager::recordFire(Scenario &s, time_t now)
{
  s.lastRun = now;
  s.fired = true;

  char idBuf[6];
  snprintf(idBuf, sizeof(idBuf), "%u", s.id);
  JsonDocument det;
  det["id"] = idBuf;
  det["name"] = s.name;
  Mqtt.publishEvent(LogLevel::INFO, LogEvent::SCENARIO_FIRE, det.as<JsonVariantConst>());
}

void ScenarioManager::check(time_t currentTime)
{
  if (_scenarios.empty())
    return;

  struct tm timeInfo;
  localtime_r(&currentTime, &timeInfo);

  // Sensor read cache shared across all scenarios for this cycle: each sensor
  // is read over I²C at most once per check() regardless of how many scenarios
  // reference it.
  SensorCacheEntry sensorCache[MAX_MODULES];
  uint8_t sensorCacheCount = 0;

  for (Scenario &s : _scenarios)
  {
    // Skip disabled scenarios. Re-arm fired state so it fires cleanly on the
    // next rising edge once re-enabled.
    if (!s.isActive)
    {
      s.fired = false;
      continue;
    }

    bool allMatch = evaluateConditions(s.conditions, &timeInfo, sensorCache, sensorCacheCount);

    // Re-fire support: with repeatInterval > 0 the scenario fires again every
    // repeatInterval seconds while conditions stay true (rounded up to the 5s
    // check cadence). Absent/0 keeps the fire-once-on-edge behavior.
    //
    // For a relay action this gives a duty cycle: the relay's auto-off timer
    // (its "duration") closes it after `duration` seconds, then the next re-fire
    // re-opens it. duration >= repeatInterval -> effectively always on (the
    // re-fire renews the timer without toggling the GPIO); duration < repeatInterval ->
    // pulses on for `duration`, off for `repeatInterval - duration`.
    bool shouldFire = allMatch &&
                      (!s.fired ||
                       (s.repeatInterval > 0 && currentTime - s.lastRun >= (time_t)s.repeatInterval));

    if (shouldFire)
    {
      DEBUG_SCENARIO("Firing scenario '%s' (id=%u)\n", s.name.c_str(), s.id);
      executeActions(s);
      recordFire(s, currentTime);
    }
    else if (!allMatch && s.fired) // re-arm for next rising edge
    {
      s.fired = false;
    }
  }
}

bool ScenarioManager::run(const char *id, time_t now)
{
  int idx = findIndex(id);
  if (idx < 0)
    return false;

  Scenario &s = _scenarios[idx];
  executeActions(s);

  // A manual run counts as a fire: record lastRun and set fired so check()
  // treats it as the current edge. This intentionally (a) suppresses an
  // immediate duplicate auto-fire if conditions already hold, and (b) starts the
  // repeatInterval clock from this run — the next automatic re-fire is one
  // interval later. A later falling edge in check() re-arms it as usual.
  recordFire(s, now);

  DEBUG_SCENARIO("Manual run of scenario id=%s\n", id);
  return true;
}
