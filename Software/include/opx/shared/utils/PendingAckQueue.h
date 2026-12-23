//
// Created by dunamis on 09/03/2026.
//

#pragma once

#include "opx/shared/core/Config.h"
#include "opx/shared/interfaces/IPlatformClock.h"
#include "opx/shared/utils/Logger.h"

#ifdef OPX_TARGET_PC
#include <mutex>
#endif

/// @brief Identifies a sent command that is waiting for its response.
struct PendingAckEntry {
  uint8_t seqNum;       ///< The sequence number it was sent with.
  uint16_t commandType; ///< The command's type.
  uint32_t sentAtMs;    ///< Clock reading when it was sent.
  uint8_t transportID;  ///< ID of the transport it was sent on.
};

/**
 * @brief Tracks sent commands that are still waiting for their
 *        acknowledgement.
 *
 * Used by CommunicationManager; you don't normally create one. When a
 * command is dispatched with `requiresAck`, CommunicationManager push()es its
 * sequence number and command type. When a CommandResponse with the same two
 * arrives, it resolve()s the entry.
 *
 * - It holds `PENDING_ACK_CAPACITY` entries (Config.h). When it's full,
 *   push() refuses the new entry, logs a warning and returns false, and
 *   CommunicationManager doesn't send the command.
 * - An entry stays until resolve(), popExpired() or clear() removes it.
 *   CommunicationManager calls popExpired() from processResponses(), so an
 *   entry whose response never arrives is removed after `ACK_TIMEOUT_MS`
 *   (Config.h).
 *
 * **Threads.** push(), resolve(), popExpired() and clear() can be called from
 * different threads or cores at once: each takes the queue's own lock, held
 * only for the call. The lock is a `std::mutex` on PC, a FreeRTOS critical
 * section (spinlock) on ESP32, and interrupts briefly switched off on other
 * microcontrollers. isEmpty(), isFull() and size() take the lock too, but
 * another thread can change the queue right after, so their answer may be
 * out of date by the time you act on it.
 *
 * @keywords ACK, sequence number, in flight, unacknowledged, requiresAck
 */
class PendingAckQueue {
public:
  /// Number of entries it holds: `PENDING_ACK_CAPACITY` (Config.h).
  static constexpr uint8_t CAPACITY = PENDING_ACK_CAPACITY;

private:
  PendingAckEntry buffer[CAPACITY];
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

  // Removes the entry i places after head; the others keep their order.
  // Call with the lock held.
  void removeAt(const uint8_t i) {
    for (uint8_t j = i; j < count - 1; j++) {
      uint8_t current = (head + j) % CAPACITY;
      uint8_t next = (head + j + 1) % CAPACITY;
      buffer[current] = buffer[next];
    }
    tail = (tail == 0) ? CAPACITY - 1 : tail - 1;
    count--;
  }

public:
  /// @brief Creates an empty queue.
  PendingAckQueue() = default;

  /// @brief Starts tracking a sent command.
  /// @param entry The command's sequence number and type.
  /// @return true if it was added; false, with a warning logged, if the queue
  ///         is full.
  bool push(const PendingAckEntry &entry) {
    lock();
    if (count == CAPACITY) {
      unlock();
      // Logged after unlock(): never log inside the critical section.
      LOG(LogLevel::OP_WARNING,
          "PendingAckQueue is full, cannot track command");
      return false;
    }
    buffer[tail] = entry;
    tail = (tail + 1) % CAPACITY;
    count++;
    unlock();
    return true;
  }

  /// @brief Stops tracking the command a response answers.
  ///
  /// Removes the oldest entry with both the sequence number and the command
  /// type; the others keep their order.
  /// @param seqNum The response's sequence number.
  /// @param commandType The response's command type.
  /// @return true if a matching entry was removed; false if none matched.
  bool resolve(const uint8_t seqNum, const uint16_t commandType) {
    lock();
    for (uint8_t i = 0; i < count; i++) {
      uint8_t idx = (head + i) % CAPACITY;
      if (buffer[idx].seqNum == seqNum &&
          buffer[idx].commandType == commandType) {
        removeAt(i);
        unlock();
        return true;
      }
    }
    unlock();
    return false;
  }

  /// @brief Removes the oldest entry that has waited `timeoutMs` or longer.
  ///
  /// The clock is read while the queue is locked, so an entry pushed with a
  /// reading of the same clock is never older than "now". Elapsed time is
  /// worked out with 32-bit unsigned subtraction, so it stays correct when
  /// the clock wraps around.
  /// @param clock The clock the entries' `sentAtMs` was read from.
  /// @param timeoutMs How long an entry may wait, in milliseconds.
  /// @param entryOut Receives the removed entry.
  /// @return true if an entry was removed; false if none has expired.
  bool popExpired(const IPlatformClock &clock, const uint32_t timeoutMs,
                  PendingAckEntry &entryOut) {
    lock();
    const uint32_t nowMs = clock.millis();
    for (uint8_t i = 0; i < count; i++) {
      const uint8_t idx = (head + i) % CAPACITY;
      if (static_cast<uint32_t>(nowMs - buffer[idx].sentAtMs) >= timeoutMs) {
        entryOut = buffer[idx];
        removeAt(i);
        unlock();
        return true;
      }
    }
    unlock();
    return false;
  }

  /// @brief Returns whether no command is waiting for its acknowledgement.
  /// @return true if it is empty.
  bool isEmpty() const {
    lock();
    const bool empty = (count == 0);
    unlock();
    return empty;
  }
  /// @brief Returns how many commands are waiting for their acknowledgement.
  /// @return The number of entries, from 0 to CAPACITY.
  uint8_t size() const {
    lock();
    const uint8_t n = count;
    unlock();
    return n;
  }
  /// @brief Returns whether the queue holds CAPACITY entries.
  /// @return true if the next push() will be refused.
  bool isFull() const {
    lock();
    const bool full = (count == CAPACITY);
    unlock();
    return full;
  }

  /// @brief Stops tracking every command.
  void clear() {
    lock();
    head = tail = count = 0;
    unlock();
  }
};
