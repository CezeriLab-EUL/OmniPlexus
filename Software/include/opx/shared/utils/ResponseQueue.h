//
// Created by dunamis on 11/03/2026.
//

#pragma once

#include "opx/shared/core/Config.h"
#include "opx/shared/types/ProtocolTypes.h"
#include "opx/shared/utils/Logger.h"

#ifdef OPX_TARGET_PC
#include <mutex>
#endif

/// @brief Holds one received response with the transport it came from.
struct QueuedResponse {
  CommandResponse response;  ///< The response.
  uint8_t sourceTransportID; ///< ID of the transport it arrived on.
};

/**
 * @brief Holds received command responses, in order, until the
 *        application's loop handles them.
 *
 * Used by CommunicationManager; you don't normally create one. Responses
 * arrive on the listen thread or task, which push()es them here.
 * CommunicationManager::processResponses() pop()s them and calls the
 * response callback, on the thread that calls it. With OpxDevice, that is
 * `loop()` through OpxDevice::update(); with OpxSession, its processing
 * thread.
 *
 * - It holds `PENDING_ACK_CAPACITY` responses (Config.h), the same capacity
 *   as PendingAckQueue.
 * - When it's full, push() drops the new response, logs a warning and
 *   returns false; the queued ones are kept. CommandQueue does the opposite.
 * - Only received responses pass through it. TIMEOUT responses for
 *   unacknowledged commands are reported directly by processResponses().
 *
 * **Threads.** push(), pop() and clear() can be called from
 * different threads or cores at once: each takes the queue's own lock, held
 * only for the call. The lock is a `std::mutex` on PC, a FreeRTOS critical
 * section (spinlock) on ESP32, and interrupts briefly switched off on other
 * microcontrollers. isEmpty(), isFull() and size() take the lock too, but
 * another thread can change the queue right after, so their answer may be
 * out of date by the time you act on it.
 *
 * @keywords acknowledgement, ACK, reply, FIFO, overflow
 */
class ResponseQueue {
public:
  /// Number of responses it holds: `PENDING_ACK_CAPACITY` (Config.h).
  static constexpr uint8_t CAPACITY = PENDING_ACK_CAPACITY;

private:
  QueuedResponse buffer[CAPACITY];
  uint8_t head = 0;
  uint8_t tail = 0;
  uint8_t count = 0;

// const and mutable so the const size queries can lock too.
#ifdef OPX_FRAMEWORK_ARDUINO
#if OPX_HAS_FREERTOS
  mutable portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
  void lock() const { taskENTER_CRITICAL(&mux); }
  void unlock() const { taskEXIT_CRITICAL(&mux); }
#elif OPX_TARGET_AVR
  mutable uint8_t savedSREG = 0;
  void lock() const {
    savedSREG = SREG;
    cli();
  }
  void unlock() const { SREG = savedSREG; }
#else
  void lock() const { noInterrupts(); }
  void unlock() const { interrupts(); }
#endif
#else
  mutable std::mutex mtx;
  void lock() const { mtx.lock(); }
  void unlock() const { mtx.unlock(); }
#endif

public:
  /// @brief Creates an empty queue.
  ResponseQueue() = default;

  /// @brief Adds a response at the end.
  /// @param response The response, copied into the queue.
  /// @param sourceTransportID ID of the transport it arrived on.
  /// @return true if it was added; false, with a warning logged, if the queue
  ///         is full.
  bool push(const CommandResponse &response, uint8_t sourceTransportID = 0) {
    lock();
    if (count == CAPACITY) {
      unlock();
      // Logged after unlock(): never log inside the critical section.
      LOG(LogLevel::OP_WARNING, "ResponseQueue is full, cannot track response");
      return false;
    }
    buffer[tail] = {response, sourceTransportID};
    tail = (tail + 1) % CAPACITY;
    count++;
    unlock();
    return true;
  }

  /// @brief Removes the oldest response.
  /// @param responseOut Receives the response and its transport's ID.
  /// @return true if a response was removed; false if the queue was empty.
  bool pop(QueuedResponse &responseOut) {
    lock();
    if (count == 0) {
      unlock();
      return false;
    }
    responseOut = buffer[head];
    head = (head + 1) % CAPACITY;
    count--;
    unlock();
    return true;
  }

  /// @brief Returns whether the queue holds no responses.
  /// @return true if it is empty.
  bool isEmpty() const {
    lock();
    const bool empty = (count == 0);
    unlock();
    return empty;
  }
  /// @brief Returns how many responses the queue holds.
  /// @return The number of responses, from 0 to CAPACITY.
  uint8_t size() const {
    lock();
    const uint8_t n = count;
    unlock();
    return n;
  }
  /// @brief Returns whether the queue holds CAPACITY responses.
  /// @return true if the next push() will be refused.
  bool isFull() const {
    lock();
    const bool full = (count == CAPACITY);
    unlock();
    return full;
  }

  /// @brief Discards every queued response.
  void clear() {
    lock();
    head = tail = count = 0;
    unlock();
  }
};
