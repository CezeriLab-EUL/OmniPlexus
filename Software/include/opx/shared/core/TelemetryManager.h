//
// Created by dunamis on 27/03/2026.
//

#pragma once

#include "opx/shared/core/CommunicationManager.h"
#include "opx/shared/core/Config.h"
#include "opx/shared/core/TriggerConfig.h"
#include "opx/shared/interfaces/IPlatformClock.h"
#include "opx/shared/types/RobotData.h"
#include "opx/shared/utils/Logger.h"

/**
 * @brief Used by OpxDevice and OpxSession to send the telemetry values you
 *        register, such as sensor readings, when their trigger says so; you
 *        don't normally create one.
 *
 * It keeps up to `MAX_TELEMETRY_SOURCES` sources (Config.h). Each has an ID
 * from the manifest, a TriggerConfig (on a change beyond a threshold, at an
 * interval, or only on request), its current value and the last value sent.
 * update() stores a new value; send(), called regularly, publishes each
 * enabled source whose trigger fires.
 *
 * Values are sent with CommunicationManager::dispatchTelemetry(), so
 * through the default transport only, not to every transport. A value
 * whose send failed still counts as sent, so it isn't retried until its
 * trigger fires again; sendOne() and sendAll() report the failure.
 *
 * @par Threads
 * It has no lock. OpxDevice calls send() from update() in `loop()`, and its
 * telemetry functions run where you call them, normally `loop()` too.
 * OpxSession calls send() on its processing thread, while registering,
 * updating and the other telemetry functions run on your thread, with no
 * lock between them.
 *
 * @keywords sensor readings, publish, threshold, interval
 */
class TelemetryManager {
private:
  struct TelemetryEntry {
    Telemetry current;
    ValueSource lastSent;
    TriggerConfig trigger;
    uint32_t lastSentTimeMs;
    bool enabled = true;
    bool active; // this is for if the slot is registered
    bool dirty;  // this is for if the slot has been updated since last send
  };

  TelemetryEntry entries[MAX_TELEMETRY_SOURCES];
  uint8_t count;
  IPlatformClock *clock;
  CommunicationManager *commManager;

  int16_t findIndex(uint16_t sourceID) const {
    for (uint8_t i = 0; i < MAX_TELEMETRY_SOURCES; i++) {
      if (entries[i].active && entries[i].current.sourceID == sourceID) {
        return i;
      }
    }
    return -1;
  }

  // Distance between two values of the same integer type (32 bits or
  // fewer), computed in that type: in uint32_t the difference is exact, with
  // no overflow and no float rounding of large values.
  template <typename T>
  static uint32_t intDistance(const ValueSource &a, const ValueSource &b) {
    const T x = static_cast<T>(a);
    const T y = static_cast<T>(b);
    return (x >= y) ? static_cast<uint32_t>(x) - static_cast<uint32_t>(y)
                    : static_cast<uint32_t>(y) - static_cast<uint32_t>(x);
  }

  bool shouldSend(const TelemetryEntry &entry) const {
    switch (entry.trigger.type) {
    case TriggerType::ON_CHANGE: {
      if (!entry.dirty)
        return false;

      // Nothing sent yet, or the type changed: there is nothing to compare
      // with, so it counts as a change.
      if (entry.lastSent.getType() == ValueType::EMPTY ||
          entry.lastSent.getType() != entry.current.getType()) {
        return true;
      }

      if (entry.current.getType() == ValueType::STRING) {
        return memcmp(entry.current.getData(), entry.lastSent.getData(),
                      entry.current.getDataSize()) != 0;
      }

      const float threshold = entry.trigger.threshold;
      uint32_t distance = 0;

      switch (entry.current.getType()) {
      case ValueType::UINT8:
        distance = intDistance<uint8_t>(entry.current, entry.lastSent);
        break;
      case ValueType::INT8:
        distance = intDistance<int8_t>(entry.current, entry.lastSent);
        break;
      case ValueType::UINT16:
        distance = intDistance<uint16_t>(entry.current, entry.lastSent);
        break;
      case ValueType::INT16:
        distance = intDistance<int16_t>(entry.current, entry.lastSent);
        break;
      case ValueType::UINT32:
        distance = intDistance<uint32_t>(entry.current, entry.lastSent);
        break;
      case ValueType::INT32:
        distance = intDistance<int32_t>(entry.current, entry.lastSent);
        break;
      case ValueType::FLOAT: {
        const float diff = static_cast<float>(entry.current) -
                           static_cast<float>(entry.lastSent);
        return diff != 0.0f && (diff >= threshold || -diff >= threshold);
      }
      default:
        return true;
      }
      // A real change only, of at least the threshold.
      return distance != 0 && static_cast<float>(distance) >= threshold;
    }

    case TriggerType::PERIODIC: {
      const uint32_t now = clock->millis();
      return (now - entry.lastSentTimeMs) >= entry.trigger.intervalMs;
    }

    case TriggerType::ON_REQUEST:
      return false;

    default:
      return false;
    }
  }

  // Returns whether the send worked. A failed send still counts as sent, so
  // send() doesn't retry it on every call.
  bool doSend(TelemetryEntry &entry) const {
    if (!commManager)
      return false;
    const bool sent = commManager->dispatchTelemetry(entry.current);
    entry.lastSent = entry.current;
    entry.lastSentTimeMs = clock->millis();
    entry.dirty = false;
    return sent;
  }

public:
  /**
   * @brief Creates a manager with no sources.
   *
   * @param clock Clock for triggers and send times. Must not be nullptr.
   * @param cm Used to send values; if nullptr, nothing is sent.
   */
  TelemetryManager(IPlatformClock *clock, CommunicationManager *cm)
      : count(0), clock(clock), commManager(cm) {
    for (uint8_t i = 0; i < MAX_TELEMETRY_SOURCES; i++) {
      entries[i].active = false;
      entries[i].dirty = false;
      entries[i].lastSentTimeMs = 0;
    }
  }

  /**
   * @brief Adds a telemetry source with a trigger.
   *
   * Its value starts empty, and it starts enabled. It isn't sent until its
   * value is first updated.
   *
   * @param sourceID The source's ID.
   * @param trigger When to send it; make it with a TriggerConfig factory
   *        function.
   * @return true if it was added; false, with a log, if the ID is already
   *         registered or `MAX_TELEMETRY_SOURCES` sources are registered.
   */
  bool registerSource(uint16_t sourceID, TriggerConfig trigger) {
    if (count >= MAX_TELEMETRY_SOURCES) {
      LOG(LogLevel::OP_ERROR, "Max telemetry sources reached");
      return false;
    }

    if (findIndex(sourceID) >= 0) {
      LOG(LogLevel::OP_WARNING, "Source ID already registered");
      return false;
    }

    for (uint8_t i = 0; i < MAX_TELEMETRY_SOURCES; i++) {
      if (!entries[i].active) {
        entries[i].active = true;
        entries[i].enabled = true;
        entries[i].trigger = trigger;
        entries[i].lastSentTimeMs = 0;
        entries[i].dirty = false;
        entries[i].current.sourceID = sourceID;
        count++;
        return true;
      }
    }
    return false;
  }

  /**
   * @brief Stores a new value for a source, to be sent when its trigger
   *        fires.
   *
   * The value's type isn't checked. Logs a warning, and stores nothing, for
   * an unregistered ID.
   *
   * @param sourceID The source's ID.
   * @param value The new value.
   */
  void update(uint16_t sourceID, const ValueSource &value) {
    const int16_t idx = findIndex(sourceID);
    if (idx < 0) {
      LOG(LogLevel::OP_WARNING, "Update for unregistered telemetry source");
      return;
    }
    static_cast<ValueSource &>(entries[idx].current) = value;
    entries[idx].dirty = true;
  }

  /**
   * @brief Sends every enabled source whose trigger fires (see
   *        TriggerConfig).
   *
   * ON_REQUEST sources, and sources never updated, are never sent here.
   * Call it regularly (OpxDevice::update() and OpxSession's processing
   * thread do).
   */
  void send() {
    for (uint8_t i = 0; i < MAX_TELEMETRY_SOURCES; i++) {
      if (!entries[i].active)
        continue;
      if (!entries[i].enabled)
        continue;
      if (entries[i].current.getType() == ValueType::EMPTY)
        continue; // never updated: nothing to send
      if (shouldSend(entries[i])) {
        doSend(entries[i]);
      }
    }
  }

  /**
   * @brief Returns a source's current value.
   *
   * @param sourceID The source's ID.
   * @return The value, empty until the first update(), or nullptr if the ID
   *         isn't registered. It points into the manager and changes with
   *         update().
   */
  const Telemetry *get(uint16_t sourceID) const {
    const int16_t idx = findIndex(sourceID);
    if (idx < 0)
      return nullptr;
    return &entries[idx].current;
  }

  /**
   * @brief Sends a source's current value now, whatever its trigger, even
   *        if it is disabled.
   *
   * It counts as a send for the trigger: an ON_CHANGE source then compares
   * with this value, and a PERIODIC interval restarts.
   *
   * @param sourceID The source's ID.
   * @return true if the value was sent; false if the send failed, or, with
   *         a warning, if the ID isn't registered or its value was never
   *         updated.
   */
  bool sendOne(uint16_t sourceID) {
    const int16_t idx = findIndex(sourceID);
    if (idx < 0) {
      LOG(LogLevel::OP_WARNING, "sendOne: unregistered telemetry source");
      return false;
    }
    if (entries[idx].current.getType() == ValueType::EMPTY) {
      LOG(LogLevel::OP_WARNING, "sendOne: telemetry source has no value yet");
      return false;
    }
    return doSend(entries[idx]);
  }

  /**
   * @brief Sends every registered source now, whatever its trigger,
   *        including disabled ones.
   *
   * Sources never updated are skipped.
   *
   * @return true if every send worked, including when there was nothing to
   *         send; false if any failed.
   */
  bool sendAll() {
    bool allSent = true;
    for (uint8_t i = 0; i < MAX_TELEMETRY_SOURCES; i++) {
      if (entries[i].active &&
          entries[i].current.getType() != ValueType::EMPTY) {
        if (!doSend(entries[i])) {
          allSent = false;
        }
      }
    }
    return allSent;
  }

  /**
   * @brief Lets send() send a source again after disable().
   *
   * @param sourceID The source's ID.
   * @return true if it is registered; false, with a warning, otherwise.
   */
  bool enable(uint16_t sourceID) {
    const int16_t idx = findIndex(sourceID);
    if (idx < 0) {
      LOG(LogLevel::OP_WARNING, "enable: unregistered telemetry source");
      return false;
    }
    entries[idx].enabled = true;
    return true;
  }

  /**
   * @brief Replaces a source's trigger.
   *
   * Its interval timer restarts from 0, so a PERIODIC source is sent at the
   * next send() once the clock has passed the interval.
   *
   * @param sourceID The source's ID.
   * @param trigger The new trigger.
   * @return true if it is registered; false, with a warning, otherwise.
   */
  bool setTrigger(uint16_t sourceID, TriggerConfig trigger) {
    const int16_t idx = findIndex(sourceID);
    if (idx < 0) {
      LOG(LogLevel::OP_WARNING, "setTrigger: unregistered telemetry source");
      return false;
    }
    entries[idx].trigger = trigger;
    entries[idx].lastSentTimeMs =
        0; // reset timer to apply new trigger immediately
    return true;
  }

  /**
   * @brief Removes a source and forgets its values.
   *
   * @param sourceID The source's ID.
   * @return true if it was registered; false, with a warning, otherwise.
   */
  bool unregisterSource(uint16_t sourceID) {
    const int16_t idx = findIndex(sourceID);
    if (idx < 0) {
      LOG(LogLevel::OP_WARNING,
          "unregisterSource: unregistered telemetry source");
      return false;
    }
    entries[idx].active = false;
    entries[idx].dirty = false;
    entries[idx].lastSentTimeMs = 0;
    entries[idx].current.clear();
    entries[idx].lastSent.clear();
    count--;
    return true;
  }

  /**
   * @brief Stops send() from sending a source; sendOne() and sendAll() still
   *        send it.
   *
   * update() still stores its new values.
   *
   * @param sourceID The source's ID.
   * @return true if it is registered; false, with a warning, otherwise.
   */
  bool disable(uint16_t sourceID) {
    const int16_t idx = findIndex(sourceID);
    if (idx < 0) {
      LOG(LogLevel::OP_WARNING, "disable: unregistered telemetry source");
      return false;
    }
    entries[idx].enabled = false;
    return true;
  }

  /**
   * @brief Returns how many sources are registered.
   *
   * @return From 0 to `MAX_TELEMETRY_SOURCES`.
   */
  uint8_t registeredCount() const { return count; }
};
