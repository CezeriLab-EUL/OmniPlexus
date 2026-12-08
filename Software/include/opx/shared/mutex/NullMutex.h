//
// Created by dunamis on 30/04/2026.
//

#pragma once
#include "opx/shared/interfaces/IMutex.h"

/**
 * @brief Stands in for a mutex where OmniPlexus runs on a single thread, so
 *        no locking is needed.
 *
 * lock() and unlock() do nothing (a no-op, dummy lock). OpxDevice uses it on
 * every microcontroller except ESP32, for example plain Arduino boards such
 * as AVR, where all OmniPlexus calls happen in loop().
 *
 * It gives no protection at all, so don't rely on it if OmniPlexus is called
 * from more than one task or from an interrupt handler.
 *
 * @keywords no-op, dummy, Arduino, AVR
 */
class NullMutex : public IMutex {
public:
  /// Does nothing.
  void lock() override {}

  /// Does nothing.
  void unlock() override {}
};
