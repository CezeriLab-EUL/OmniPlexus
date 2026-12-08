//
// Created by dunamis on 27/03/2026.
//

#pragma once

#include "opx/shared/core/platform.h" // IWYU pragma: keep

/**
 * @brief Gives OmniPlexus a millisecond time source on any platform.
 *
 * Used as a timer for periodic telemetry and heartbeats, and for timeouts
 * that detect devices that have gone silent. OmniPlexus uses PlatformClock,
 * which picks the right source for each platform; implement this interface
 * only to supply your own time source, for example a fake clock in tests.
 *
 * What an implementation must provide: millis(), like Arduino's millis(),
 * counts milliseconds from an arbitrary starting point and never goes
 * backwards, except that the 32-bit count wraps around to 0 (rolls over)
 * after about 49.7 days. Callers measure elapsed time as `now - earlier` in
 * unsigned 32-bit arithmetic, which stays correct across the rollover.
 *
 * Unlike the other interfaces, it has no virtual destructor, so don't delete
 * an implementation through an IPlatformClock pointer.
 *
 * @keywords millis, timer, timeout, elapsed time, rollover
 */
class IPlatformClock {
public:
  /**
   * @brief Returns the current time in milliseconds.
   *
   * Must be cheap and must not block, because it is read often.
   *
   * @return Milliseconds since an arbitrary starting point, wrapping around
   *         after 2^32 - 1.
   */
  virtual uint32_t millis() const = 0;
};
