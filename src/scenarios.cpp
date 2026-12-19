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
  _dirty = false;
  load();

  DEBUG_SCENARIO("Loaded %d scenarios\n", count());
}

void ScenarioManager::load()
{
  File file = LittleFS.open(SCENARIOS_FILE, "r");
  if (!file)
  {
    DEBUG_SCENARIO("No scenarios file found, starting empty\n");
    return;
  }

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, file);
  file.close();

  if (err)
  {
    DEBUG_SCENARIO("JSON parse error: %s, starting empty\n", err.c_str());
    return;
  }

  // Fully re-validate loaded scenarios. Persisted files can be hand-edited,
  // imported via /config/import (which writes raw JSON), or written by a
  // different firmware version.
  for (JsonObjectConst obj : doc.as<JsonArrayConst>())
  {
    if (_scenarios.size() >= MAX_SCENARIOS)
      break;

    // IDs are persisted as strings; accept plain numbers from hand edits too.
    uint16_t id = obj[SKey::ID].is<const char *>() ? parseId(obj[SKey::ID])
                                                   : obj[SKey::ID].as<uint16_t>();
    Scenario s;
    if (id == 0 || indexOfId(id) >= 0 || parse(obj, s) != nullptr)
    {
      DEBUG_SCENARIO("Discarding invalid scenario (id=%u)\n", id);
      continue;
    }
    s.id = id;
    measure(s);
    _scenarios.push_back(std::move(s));
  }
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
// Parsing & validation
// =============================================================================

// True if `v` is a string longer than maxLen. Non-strings/absent pass (their
// type is checked separately where it matters).
static bool tooLong(JsonVariantConst v, size_t maxLen)
{
  const char *s = v.as<const char *>();
  return s && strlen(s) > maxLen;
}

static const char *parseCondition(JsonObjectConst cond, Condition &c)
{
  const char *type = cond[SKey::TYPE];
  if (!type)
    return "Condition missing 'type'";

  if (strcmp(type, SVal::TIME) == 0)
  {
    if (!cond[SKey::HOUR].is<int>() || !cond[SKey::MINUTE].is<int>())
    {
      return "Time condition requires 'hour' and 'minute'";
    }
    int hour = cond[SKey::HOUR];
    int minute = cond[SKey::MINUTE];
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59)
    {
      return "Invalid time values";
    }
    c.type = ConditionType::TIME;
    c.startMin = hour * 60 + minute;
  }
  else if (strcmp(type, SVal::TIME_RANGE) == 0)
  {
    if (!cond[SKey::START_HOUR].is<int>() || !cond[SKey::START_MINUTE].is<int>() ||
        !cond[SKey::END_HOUR].is<int>() || !cond[SKey::END_MINUTE].is<int>())
    {
      return "timeRange requires startHour, startMinute, endHour, endMinute";
    }
    int startHour = cond[SKey::START_HOUR];
    int startMinute = cond[SKey::START_MINUTE];
    int endHour = cond[SKey::END_HOUR];
    int endMinute = cond[SKey::END_MINUTE];
    if (startHour < 0 || startHour > 23 || endHour < 0 || endHour > 23 ||
        startMinute < 0 || startMinute > 59 || endMinute < 0 || endMinute > 59)
    {
      return "Invalid timeRange values";
    }
    if (startHour * 60 + startMinute == endHour * 60 + endMinute)
    {
      return "timeRange start and end must differ";
    }
    c.type = ConditionType::TIME_RANGE;
    c.startMin = startHour * 60 + startMinute;
    c.endMin = endHour * 60 + endMinute;
  }
  else if (strcmp(type, SVal::DAY_OF_WEEK) == 0)
  {
    JsonArrayConst days = cond[SKey::DAYS];
    if (days.isNull() || days.size() != 7)
    {
      return "dayOfWeek condition requires 'days' array of 7 booleans";
    }
    c.type = ConditionType::DAY_OF_WEEK;
    c.days = 0;
    for (uint8_t i = 0; i < 7; i++)
    {
      if (days[i].as<bool>())
        c.days |= 1 << i;
    }
  }
  else if (strcmp(type, SVal::SENSOR_VALUE) == 0)
  {
    if (!cond[SKey::SENSOR_ID].is<const char *>())
    {
      return "sensorValue condition requires 'sensorId'";
    }
    if (tooLong(cond[SKey::SENSOR_ID], SCENARIO_MAX_UID_LEN))
    {
      return "sensorValue 'sensorId' is too long";
    }
    const char *op = cond[SKey::OPERATOR] | "";
    if (strcmp(op, SVal::OP_GT) == 0)
      c.op = CompareOp::GT;
    else if (strcmp(op, SVal::OP_LT) == 0)
      c.op = CompareOp::LT;
    else if (strcmp(op, SVal::OP_EQ) == 0)
      c.op = CompareOp::EQ;
    else
      return "sensorValue condition requires 'operator' (gt, lt, eq)";
    if (!cond[SKey::VALUE].is<float>())
    {
      return "sensorValue condition requires 'value'";
    }
    c.type = ConditionType::SENSOR_VALUE;
    c.sensorId = cond[SKey::SENSOR_ID].as<const char *>();
    c.value = cond[SKey::VALUE].as<float>();
  }
  else
  {
    return "Unknown condition type";
  }
  return nullptr;
}

static const char *parseAction(JsonObjectConst action, Action &a)
{
  const char *type = action[SKey::TYPE];
  if (!type)
    return "Action missing 'type'";

  if (strcmp(type, SVal::RELAY) == 0)
  {
    if (!action[SKey::RELAY_ID].is<int>())
    {
      return "Action missing 'relayId'";
    }
    int relayId = action[SKey::RELAY_ID];
    if (relayId < 1 || relayId > NUM_RELAYS)
    {
      return "Invalid relayId in action";
    }
    const char *state = action[SKey::STATE] | "";
    if (strcmp(state, SVal::ON) != 0 && strcmp(state, SVal::OFF) != 0)
    {
      return "Action requires 'state' (on or off)";
    }
    a.type = ActionType::RELAY;
    a.relayId = relayId;
    a.on = strcmp(state, SVal::ON) == 0;
    // Positive duration is required for "on": a relay turned on by a scenario
    // is always driven through an auto-off timer, so 0 (no timer = latched on
    // forever) is rejected to avoid a relay that never closes. An "off"
    // action keeps a duration it was given (unused), so the GUI gets it back
    // when the action is switched to "on" again.
    bool hasDuration = action[SKey::DURATION].is<int>() && action[SKey::DURATION].as<int>() > 0;
    if (a.on && !hasDuration)
    {
      return "Action with state 'on' requires positive 'duration'";
    }
    if (hasDuration)
      a.duration = action[SKey::DURATION].as<int>();
  }
  else if (strcmp(type, SVal::DRIVER) == 0)
  {
    if (!action[SKey::UID].is<const char *>())
    {
      return "driver action requires 'uid'";
    }
    if (tooLong(action[SKey::UID], SCENARIO_MAX_UID_LEN))
    {
      return "driver action 'uid' is too long";
    }
    if (!action[SKey::CMD].is<int>())
    {
      return "driver action requires 'cmd'";
    }
    if (action[SKey::CMD].as<int>() < 0 || action[SKey::CMD].as<int>() > 255)
    {
      return "driver action 'cmd' must be 0-255";
    }
    a.type = ActionType::DRIVER;
    a.uid = action[SKey::UID].as<const char *>();
    a.cmd = action[SKey::CMD].as<int>();
  }
  else if (strcmp(type, SVal::CALL_URL) == 0)
  {
    const char *url = action[SKey::URL] | "";
    if (url[0] == '\0')
    {
      return "callUrl action requires 'url'";
    }
    if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0)
    {
      return "callUrl 'url' must start with http:// or https://";
    }
    const char *method = action[SKey::METHOD] | "";
    if (strcmp(method, SVal::GET) != 0 && strcmp(method, SVal::POST) != 0)
    {
      return "callUrl action requires 'method' (GET or POST)";
    }
    if (strlen(url) > CALL_URL_MAX_URL_LEN)
    {
      return "callUrl 'url' is too long";
    }
    if (tooLong(action[SKey::HEADERS], CALL_URL_MAX_HEADERS_LEN))
    {
      return "callUrl 'headers' is too long";
    }
    if (tooLong(action[SKey::BODY], CALL_URL_MAX_BODY_LEN))
    {
      return "callUrl 'body' is too long";
    }
    a.type = ActionType::CALL_URL;
    a.url = url;
    a.post = strcmp(method, SVal::POST) == 0;
    a.headers = action[SKey::HEADERS] | "";
    a.body = action[SKey::BODY] | "";
  }
  else if (strcmp(type, SVal::DISPLAY_ACT) == 0)
  {
    if (!action[SKey::TIMEOUT].is<int>() || action[SKey::TIMEOUT].as<int>() < 0)
    {
      return "display action requires non-negative 'timeout'";
    }
    static const char *const rowKeys[4] = {SKey::ROW0, SKey::ROW1, SKey::ROW2, SKey::ROW3};
    for (uint8_t i = 0; i < 4; i++)
    {
      if (tooLong(action[rowKeys[i]], SCENARIO_MAX_ROW_LEN))
      {
        return "display action row text is too long";
      }
    }
    a.type = ActionType::DISPLAY_TEXT;
    a.timeout = action[SKey::TIMEOUT].as<int>();
    for (uint8_t i = 0; i < 4; i++)
    {
      a.rows[i] = action[rowKeys[i]] | "";
    }
  }
  else
  {
    return "Unknown action type";
  }
  return nullptr;
}

const char *ScenarioManager::parse(JsonObjectConst input, Scenario &out) const
{
  if (!input[SKey::NAME].is<const char *>())
  {
    return "Missing or invalid 'name'";
  }
  if (tooLong(input[SKey::NAME], SCENARIO_MAX_NAME_LEN))
  {
    return "'name' is too long";
  }

  JsonArrayConst conditions = input[SKey::CONDITIONS];
  if (conditions.isNull())
  {
    return "Missing 'conditions' array";
  }
  if (conditions.size() == 0)
  {
    return "At least one condition is required";
  }
  if (conditions.size() > SCENARIO_MAX_CONDITIONS)
  {
    return "Too many conditions";
  }
  out.conditions.clear();
  out.conditions.reserve(conditions.size());
  for (JsonObjectConst cond : conditions)
  {
    Condition c;
    const char *err = parseCondition(cond, c);
    if (err)
      return err;
    out.conditions.push_back(std::move(c));
  }

  JsonArrayConst actions = input[SKey::ACTIONS];
  if (actions.isNull())
  {
    return "Missing 'actions' array";
  }
  if (actions.size() == 0)
  {
    return "At least one action is required";
  }
  if (actions.size() > SCENARIO_MAX_ACTIONS)
  {
    return "Too many actions";
  }
  out.actions.clear();
  out.actions.reserve(actions.size());
  for (JsonObjectConst action : actions)
  {
    Action a;
    const char *err = parseAction(action, a);
    if (err)
      return err;
    out.actions.push_back(std::move(a));
  }

  // Optional: re-fire interval (seconds). Absent/0 = fire once on edge.
  out.repeatInterval = 0;
  if (!input[SKey::REPEAT_INTERVAL].isNull())
  {
    if (!input[SKey::REPEAT_INTERVAL].is<int>() || input[SKey::REPEAT_INTERVAL].as<int>() < 0)
    {
      return "repeatInterval must be a non-negative integer (seconds)";
    }
    out.repeatInterval = input[SKey::REPEAT_INTERVAL].as<int>();
  }

  // Enable flag is required and must be a boolean.
  if (!input[SKey::IS_ACTIVE].is<bool>())
  {
    return "isActive must be a boolean";
  }
  out.isActive = input[SKey::IS_ACTIVE].as<bool>();
  out.name = input[SKey::NAME].as<const char *>();
  return nullptr;
}

void ScenarioManager::measure(Scenario &s) const
{
  JsonDocument doc;
  toJson(s, doc.to<JsonObject>(), false);
  s.jsonSize = measureJson(doc);
}

// =============================================================================
// Serialization
// =============================================================================

void ScenarioManager::toJson(const Scenario &s, JsonObject out, bool withRuntime) const
{
  char idBuf[6];  // non-const char[]: ArduinoJson copies it
  snprintf(idBuf, sizeof(idBuf), "%u", s.id);
  out[SKey::ID] = idBuf;
  out[SKey::NAME] = s.name;

  JsonArray conditions = out[SKey::CONDITIONS].to<JsonArray>();
  for (const Condition &c : s.conditions)
  {
    JsonObject o = conditions.add<JsonObject>();
    switch (c.type)
    {
    case ConditionType::TIME:
      o[SKey::TYPE] = SVal::TIME;
      o[SKey::HOUR] = c.startMin / 60;
      o[SKey::MINUTE] = c.startMin % 60;
      break;
    case ConditionType::TIME_RANGE:
      o[SKey::TYPE] = SVal::TIME_RANGE;
      o[SKey::START_HOUR] = c.startMin / 60;
      o[SKey::START_MINUTE] = c.startMin % 60;
      o[SKey::END_HOUR] = c.endMin / 60;
      o[SKey::END_MINUTE] = c.endMin % 60;
      break;
    case ConditionType::DAY_OF_WEEK:
    {
      o[SKey::TYPE] = SVal::DAY_OF_WEEK;
      JsonArray days = o[SKey::DAYS].to<JsonArray>();
      for (uint8_t i = 0; i < 7; i++)
        days.add((c.days & (1 << i)) != 0);
      break;
    }
    case ConditionType::SENSOR_VALUE:
      o[SKey::TYPE] = SVal::SENSOR_VALUE;
      o[SKey::SENSOR_ID] = c.sensorId;
      o[SKey::OPERATOR] = c.op == CompareOp::GT ? SVal::OP_GT
                          : c.op == CompareOp::LT ? SVal::OP_LT
                                                  : SVal::OP_EQ;
      o[SKey::VALUE] = c.value;
      break;
    }
  }

  JsonArray actions = out[SKey::ACTIONS].to<JsonArray>();
  for (const Action &a : s.actions)
  {
    JsonObject o = actions.add<JsonObject>();
    switch (a.type)
    {
    case ActionType::RELAY:
      o[SKey::TYPE] = SVal::RELAY;
      o[SKey::RELAY_ID] = a.relayId;
      o[SKey::STATE] = a.on ? SVal::ON : SVal::OFF;
      if (a.duration > 0)
        o[SKey::DURATION] = a.duration;
      break;
    case ActionType::DRIVER:
      o[SKey::TYPE] = SVal::DRIVER;
      o[SKey::UID] = a.uid;
      o[SKey::CMD] = a.cmd;
      break;
    case ActionType::CALL_URL:
      o[SKey::TYPE] = SVal::CALL_URL;
      o[SKey::URL] = a.url;
      o[SKey::METHOD] = a.post ? SVal::POST : SVal::GET;
      if (a.headers.length() > 0)
        o[SKey::HEADERS] = a.headers;
      if (a.body.length() > 0)
        o[SKey::BODY] = a.body;
      break;
    case ActionType::DISPLAY_TEXT:
      o[SKey::TYPE] = SVal::DISPLAY_ACT;
      o[SKey::ROW0] = a.rows[0];
      o[SKey::ROW1] = a.rows[1];
      o[SKey::ROW2] = a.rows[2];
      o[SKey::ROW3] = a.rows[3];
      o[SKey::TIMEOUT] = a.timeout;
      break;
    }
  }

  if (s.repeatInterval > 0)
    out[SKey::REPEAT_INTERVAL] = s.repeatInterval;
  out[SKey::IS_ACTIVE] = s.isActive;

  if (withRuntime)
  {
    if (s.lastRun > 0)
      out[SKey::LAST_RUN] = (long)s.lastRun;
    else
      out[SKey::LAST_RUN] = nullptr;
  }
}

void ScenarioManager::serializeEach(const std::function<void(const String &)> &emit) const
{
  for (const Scenario &s : _scenarios)
  {
    JsonDocument doc;
    toJson(s, doc.to<JsonObject>(), true);
    String json;
    serializeJson(doc, json);
    emit(json);
  }
}

void ScenarioManager::serialize(String &output) const
{
  output = "[";
  bool first = true;
  serializeEach([&](const String &json) {
    if (!first)
      output += ",";
    first = false;
    output += json;
  });
  output += "]";
}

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
  measure(s);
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
  measure(s);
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
  Mqtt.publishEventJson(LogLevel::INFO, LogEvent::SCENARIO_FIRE, det.as<JsonVariantConst>());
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
    // re-fire is a no-op while the timer is live); duration < repeatInterval ->
    // pulses on for `duration`, off for `repeatInterval - duration`.
    bool shouldFire = allMatch &&
                      (!s.fired ||
                       (s.repeatInterval > 0 && currentTime - s.lastRun >= (time_t)s.repeatInterval));

    if (shouldFire)
    {
      DEBUG_SCENARIO("Firing scenario '%s' (id=%u)\n", s.name.c_str(), s.id);
      executeActions(s.actions, currentTime);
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
  executeActions(s.actions, now);

  // A manual run counts as a fire: record lastRun and set fired so check()
  // treats it as the current edge. This intentionally (a) suppresses an
  // immediate duplicate auto-fire if conditions already hold, and (b) starts the
  // repeatInterval clock from this run — the next automatic re-fire is one
  // interval later. A later falling edge in check() re-arms it as usual.
  recordFire(s, now);

  DEBUG_SCENARIO("Manual run of scenario id=%s\n", id);
  return true;
}
