#include "scenarios.h"

bool ScenarioManager::measure(Scenario &s) const
{
  JsonDocument doc;
  toJson(s, doc.to<JsonObject>(), false);
  if (doc.overflowed()) return false;
  s.jsonSize = measureJson(doc);
  return true;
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
      o[SKey::UID] = *a.uid;
      o[SKey::CMD] = a.cmd;
      break;
    case ActionType::CALL_URL:
      o[SKey::TYPE] = SVal::CALL_URL;
      o[SKey::URL] = a.request->url;
      o[SKey::METHOD] = a.request->post ? SVal::POST : SVal::GET;
      if (a.request->headers.length() > 0)
        o[SKey::HEADERS] = a.request->headers;
      if (a.request->body.length() > 0)
        o[SKey::BODY] = a.request->body;
      break;
    case ActionType::DISPLAY_TEXT:
      o[SKey::TYPE] = SVal::DISPLAY_ACT;
      o[SKey::ROW0] = a.display->rows[0];
      o[SKey::ROW1] = a.display->rows[1];
      o[SKey::ROW2] = a.display->rows[2];
      o[SKey::ROW3] = a.display->rows[3];
      o[SKey::TIMEOUT] = a.display->timeout;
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

bool ScenarioManager::serializeEach(const std::function<void(const String &)> &emit) const
{
  for (const Scenario &s : _scenarios)
  {
    JsonDocument doc;
    toJson(s, doc.to<JsonObject>(), true);
    String json;
    size_t expected = measureJson(doc);
    if (doc.overflowed() || !json.reserve(expected) ||
        serializeJson(doc, json) != expected || json.length() != expected)
      return false;
    emit(json);
  }
  return true;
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

