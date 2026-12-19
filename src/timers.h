/**
 * DripDrop - Timer Manager
 * 
 * Handles one-time relay activation timers.
 */

#ifndef DRIPDROP_TIMERS_H
#define DRIPDROP_TIMERS_H

#include <Arduino.h>
#include "types.h"
#include "config.h"

// =============================================================================
// Timer Manager Class
// =============================================================================

class TimerManager {
public:
  /**
   * Initialize timers - call once in setup()
   */
  void begin();
  
  /**
   * Check timers and update relay states - call periodically in loop()
   * @param nowMs Monotonic milliseconds
   */
  void check(uint32_t nowMs);
  
  /**
   * Start a timer for a relay
   * @param relayId 1-based relay ID
   * @param durationSeconds Duration in seconds
   * @param source Logical owner the relay reports while the timer runs
   *               (TIMER for user timers, SCENARIO for scenario auto-off)
   * @return true if timer was set
   */
  bool start(uint8_t relayId, uint32_t durationSeconds, RelaySource source = RelaySource::TIMER);

  /**
   * Turn a relay on manually (REST/MQTT). With a manual on-time limit set, a
   * failsafe timer owned by MANUAL turns it off after that long; the relay
   * still reports MANUAL and keeps manual priority.
   * @param relayId 1-based relay ID
   * @return true if the relay was found
   */
  bool manualOn(uint8_t relayId);
  void off(uint8_t relayId);
  void allOff();
  void scenario(uint8_t relayId, bool on, uint32_t seconds, bool renew);

  /**
   * Failsafe limit for manualOn() in seconds; 0 = no limit.
   */
  uint32_t getManualMaxOnSec() const { return _manualMaxOnSec; }
  void setManualMaxOnSec(uint32_t seconds) { _manualMaxOnSec = seconds; }
  
  /**
   * Abort/cancel a timer
   * @param relayId 1-based relay ID
   * @return true if timer was cancelled
   */
  bool abort(uint8_t relayId);
  
  /**
   * Abort all active timers
   */
  void abortAll();
  
  /**
   * Get timer by relay index
   * @param index 0-based relay index
   * @return Pointer to timer, nullptr if invalid
   */
  Timer* get(uint8_t index);
  const Timer* get(uint8_t index) const;
  
  /**
   * Check if a relay has an active timer
   */
  bool isActive(uint8_t relayId, uint32_t nowMs) const;
  
  /**
   * Get remaining time for a relay's timer
   * @return Remaining seconds, or 0 if no active timer
   */
  uint32_t getRemainingSeconds(uint8_t relayId, uint32_t nowMs) const;

private:
  Timer _timers[NUM_RELAYS];
  uint32_t _manualMaxOnSec = DEFAULT_MANUAL_MAX_ON_SEC;

  /**
   * Turn relay `index` off as its timer ends, unless manual control by
   * another owner outranks the timer. Reports the change either way.
   */
  void releaseRelay(uint8_t index);
};

// Global instance
extern TimerManager Timers;

#endif // DRIPDROP_TIMERS_H
