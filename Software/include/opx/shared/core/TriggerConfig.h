//
// Created by dunamis on 27/03/2026.
//

#pragma once

#include "opx/shared/core/platform.h" // IWYU pragma: keep

/**
 * @brief When a registered telemetry source is sent automatically.
 *
 * Make a TriggerConfig with its factory functions instead of setting this
 * yourself.
 */
enum class TriggerType : uint8_t {
  ON_CHANGE = 0x00, ///< When its value changes; see TriggerConfig::onChange().
  PERIODIC = 0x01,  ///< At a fixed interval; see TriggerConfig::periodic().
  ON_REQUEST = 0x02 ///< Never by itself; see TriggerConfig::onRequest().
};

/**
 * @brief Chooses when a telemetry source is sent: when its value changes,
 *        at a fixed interval, or only when you ask.
 *
 * Pass one to registerTelemetry() or setTelemetryTrigger() on OpxDevice or
 * OpxSession. Always make it with onChange(), periodic() or onRequest(): a
 * TriggerConfig declared without one has no valid type or value.
 *
 * Triggers are checked each time OmniPlexus sends telemetry (in
 * OpxDevice::update(), and on OpxSession's processing thread), so a change
 * or an elapsed interval is acted on at the next check, not instantly.
 * onChange() takes a threshold (a deadband: smaller changes aren't sent);
 * periodic() sets the update rate as an interval.
 *
 * @keywords threshold, deadband, interval, update rate
 */
struct TriggerConfig {
  TriggerType type; ///< Which trigger this is.
  union {
    float threshold;     ///< ON_CHANGE only: smallest change that is sent.
    uint32_t intervalMs; ///< PERIODIC only: time between sends, in ms.
  };

  /**
   * @brief Makes a trigger that sends the value after an update when it
   *        differs enough from the last value sent.
   *
   * - Numbers are compared as float, and a change is sent when the new
   *   value differs from the last value sent by at least `threshold`, up or
   *   down. For integer types, any threshold above 0 and up to 1 sends every
   *   change. A threshold of 0 or less sends every update, even of the same
   *   value.
   * - It compares with the last value sent, not the previous update, so
   *   small changes add up until they reach the threshold.
   * - UINT32 and INT32 values above about 16 million lose precision as
   *   float, so a small change of a large value may not be seen.
   * - A string is sent whenever its text changes; `threshold` is ignored.
   * - Before the first send, the last value counts as 0 (or an empty
   *   string), so a first value that close to 0 isn't sent.
   *
   * @param threshold Smallest change to send, in the value's own units.
   * @return The trigger.
   */
  static TriggerConfig onChange(const float threshold) {
    TriggerConfig config;
    config.type = TriggerType::ON_CHANGE;
    config.threshold = threshold;
    return config;
  }

  /**
   * @brief Makes a trigger that sends the current value every
   *        `intervalMs`, whether or not it changed.
   *
   * It is sent even before the value is first updated, as an empty value.
   * The first send comes once the clock has passed `intervalMs`, so usually
   * at the first check after registering. Each interval counts from the
   * previous send, so the timing drifts by up to one check.
   *
   * @param intervalMs Time between sends, in milliseconds; 0 sends at every
   *        check.
   * @return The trigger.
   */
  static TriggerConfig periodic(const uint32_t intervalMs) {
    TriggerConfig config;
    config.type = TriggerType::PERIODIC;
    config.intervalMs = intervalMs;
    return config;
  }

  /**
   * @brief Makes a trigger that never sends the value by itself; send it
   *        with sendTelemetryNow() on OpxDevice or OpxSession.
   *
   * @return The trigger.
   */
  static TriggerConfig onRequest() {
    TriggerConfig config;
    config.type = TriggerType::ON_REQUEST;
    config.intervalMs = 0;
    return config;
  }
};
