/**
 * DripDrop - Scenario condition evaluation
 *
 * ScenarioManager members that decide whether a scenario's conditions currently
 * hold. Split out of scenarios.cpp; compiled as its own translation unit for the
 * esp32dev build and #included by the native test harness.
 */

#include "scenarios.h"
#include "modules.h"

bool ScenarioManager::evaluateConditions(const std::vector<Condition> &conditions, const struct tm *timeInfo,
                                         SensorCacheEntry *cache, uint8_t &cacheCount) const
{
  const int nowMins = timeInfo->tm_hour * 60 + timeInfo->tm_min;

  for (const Condition &c : conditions)
  {
    switch (c.type)
    {
    case ConditionType::TIME:
      if (nowMins != c.startMin)
        return false;
      break;

    case ConditionType::TIME_RANGE:
    {
      // Start-inclusive, end-exclusive window in minutes-of-day. When start >=
      // end the window wraps past midnight (e.g. 22:00-06:00). This is a gate:
      // the engine's edge detection fires the scenario once on window entry.
      bool inRange = (c.startMin < c.endMin)
                         ? (nowMins >= c.startMin && nowMins < c.endMin)
                         : (nowMins >= c.startMin || nowMins < c.endMin);
      if (!inRange)
        return false;
      break;
    }

    case ConditionType::DAY_OF_WEEK:
      if (!(c.days & (1 << timeInfo->tm_wday))) // tm_wday: 0=Sun, 6=Sat
        return false;
      break;

    case ConditionType::SENSOR_VALUE:
    {
      uint8_t addr = Modules.addrForUid(c.sensorId.c_str());
      if (addr == 0)
        return false;
      float reading;
      if (!readSensorCached(addr, reading, cache, cacheCount))
        return false;

      bool pass = (c.op == CompareOp::GT)   ? reading > c.value
                  : (c.op == CompareOp::LT) ? reading < c.value
                                            : reading == c.value;
      if (!pass)
        return false;
      break;
    }
    }
  }

  return true;
}

bool ScenarioManager::readSensorCached(uint8_t addr, float &value,
                                       SensorCacheEntry *cache, uint8_t &cacheCount) const
{
  for (uint8_t i = 0; i < cacheCount; i++)
  {
    if (cache[i].addr == addr)
    {
      if (!cache[i].ok)
        return false;
      value = cache[i].value;
      return true;
    }
  }

  SensorResponse resp;
  bool ok = Modules.readModule(addr, resp);

  if (cacheCount < MAX_MODULES)
  {
    cache[cacheCount].addr = addr;
    cache[cacheCount].ok = ok;
    cache[cacheCount].value = ok ? resp.value : 0.0f;
    cacheCount++;
  }

  if (!ok)
    return false;
  value = resp.value;
  return true;
}
