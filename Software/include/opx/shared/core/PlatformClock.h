//
// Created by dunamis on 27/03/2026.
//

#pragma once

#include "opx/shared/core/Config.h" // IWYU pragma: keep
#include "opx/shared/interfaces/IPlatformClock.h"

#ifdef OPX_FRAMEWORK_ARDUINO
#include <Arduino.h>

/**
 * @brief Reads the current time in milliseconds from the platform's own
 *        clock.
 *
 * The header defines one version of this class per platform:
 * - Arduino builds (every board): Arduino's millis().
 * - STM32 without Arduino: HAL_GetTick(), the STM32 HAL's tick counter. It
 *   is driven by the SysTick timer and counts milliseconds since HAL_Init()
 *   with the HAL's default 1 kHz tick.
 * - PC hosts: std::chrono::steady_clock, cut down to 32 bits. Its starting
 *   point is arbitrary (often when the computer started).
 *
 * On every platform the count is 32 bits and wraps around after about 49.7
 * days; see IPlatformClock for how to measure time across that.
 *
 * OpxDevice and OpxSession each own one, so you rarely need to create one.
 *
 * @keywords HAL_GetTick, SysTick, steady_clock, std::chrono, timer
 */
class PlatformClock : public IPlatformClock {
public:
  /**
   * @brief Returns the current time in milliseconds.
   *
   * @return Milliseconds from the platform's clock (see the class
   *         description for the source and starting point).
   */
  uint32_t millis() const override { return ::millis(); }
};
#elif OPX_TARGET_STM32
#include "stm32_hal.h"

class PlatformClock : public IPlatformClock {
public:
  uint32_t millis() const override { return HAL_GetTick(); }
};
#else
#include <chrono>

class PlatformClock : public IPlatformClock {
public:
  uint32_t millis() const override {
    using namespace std::chrono;
    return static_cast<uint32_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch())
            .count());
  }
};

#endif
