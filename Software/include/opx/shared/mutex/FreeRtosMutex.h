//
// Created by dunamis on 30/04/2026.
//

#pragma once

#include "opx/shared/core/Config.h" // IWYU pragma: keep

#if OPX_HAS_FREERTOS
#include "opx/shared/interfaces/IMutex.h"
#include "opx/shared/utils/Logger.h"
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

/**
 * @brief Locks with a FreeRTOS mutex, so OmniPlexus can send and listen from
 *        separate tasks.
 *
 * OpxDevice uses two of these on ESP32, where it listens in its own FreeRTOS
 * task while your sketch sends from loop(). The header only declares it when
 * the platform has FreeRTOS (OPX_HAS_FREERTOS).
 *
 * It wraps a FreeRTOS mutex semaphore, so it has priority inheritance: a
 * low-priority task holding the lock is temporarily raised to the priority
 * of a higher-priority task waiting for it. It is not recursive. FreeRTOS
 * mutexes can't be used from an interrupt handler (ISR), so don't call
 * lock() or unlock() there. It can't be copied or moved.
 *
 * If FreeRTOS can't create the mutex (its heap is full), the constructor
 * logs an error and the object doesn't lock at all: lock() and unlock() do
 * nothing, so OmniPlexus keeps running but without protection.
 *
 * @keywords ESP32, task, semaphore, priority inheritance, ISR
 */
class FreeRtosMutex : public IMutex {
  SemaphoreHandle_t mutex;

public:
  /// Creates the FreeRTOS mutex, allocating it from the FreeRTOS heap. Logs
  /// an error if that fails.
  FreeRtosMutex() {
    mutex = xSemaphoreCreateMutex();
    if (!mutex) {
      LOG(LogLevel::OP_ERROR,
          "FreeRtosMutex: could not create mutex, locking disabled");
    }
  }

  /// Deletes the FreeRTOS mutex. It must not be locked at this point.
  ~FreeRtosMutex() {
    if (mutex) {
      vSemaphoreDelete(mutex);
    }
  }

  FreeRtosMutex(const FreeRtosMutex &) = delete;
  FreeRtosMutex &operator=(const FreeRtosMutex &) = delete;
  FreeRtosMutex(FreeRtosMutex &&) = delete;
  FreeRtosMutex &operator=(FreeRtosMutex &&) = delete;

  /// Waits, with no timeout, until the calling task holds the lock. Does
  /// nothing if the mutex couldn't be created.
  void lock() override {
    if (mutex) {
      xSemaphoreTake(mutex, portMAX_DELAY);
    }
  }

  /// Releases the lock held by the calling task. Does nothing if the mutex
  /// couldn't be created.
  void unlock() override {
    if (mutex) {
      xSemaphoreGive(mutex);
    }
  }
};
#endif
