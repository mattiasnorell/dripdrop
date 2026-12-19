#include "scenarios.h"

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
      if (!days[i].is<bool>()) return "dayOfWeek requires boolean values";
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
    if (c.sensorId.length() != strlen(cond[SKey::SENSOR_ID].as<const char *>())) return "Insufficient memory";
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
    a.uid.reset(new (std::nothrow) String(action[SKey::UID].as<const char *>()));
    if (!a.uid || a.uid->length() != strlen(action[SKey::UID].as<const char *>()))
      return "Insufficient memory";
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
    a.request.reset(new (std::nothrow) UrlAction);
    if (!a.request) return "Insufficient memory";
    a.request->url = url;
    a.request->post = strcmp(method, SVal::POST) == 0;
    a.request->headers = action[SKey::HEADERS] | "";
    a.request->body = action[SKey::BODY] | "";
    if (a.request->url.length() != strlen(url) || a.request->headers.length() != strlen(action[SKey::HEADERS] | "") ||
        a.request->body.length() != strlen(action[SKey::BODY] | "")) return "Insufficient memory";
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
    if (action[SKey::TIMEOUT].as<uint32_t>() > UINT32_MAX / 1000U) return "display timeout too long";
    a.display.reset(new (std::nothrow) DisplayAction);
    if (!a.display) return "Insufficient memory";
    a.display->timeout = action[SKey::TIMEOUT].as<int>();
    for (uint8_t i = 0; i < 4; i++)
    {
      a.display->rows[i] = action[rowKeys[i]] | "";
      if (a.display->rows[i].length() != strlen(action[rowKeys[i]] | "")) return "Insufficient memory";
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
  if (out.name.length() != strlen(input[SKey::NAME].as<const char *>())) return "Insufficient memory";
  return nullptr;
}

