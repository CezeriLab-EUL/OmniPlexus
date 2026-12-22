//
// Created by dunamis on 09/03/2026.
//

#pragma once

#include "opx/shared/core/Config.h"
#include "opx/shared/utils/Logger.h"

#ifdef OPX_TARGET_PC
#include <mutex>
#endif

/// @brief Identifies a sent command that is waiting for its response.
struct PendingAckEntry {
  uint8_t seqNum;       ///< The sequence number it was sent with.
  uint16_t commandType; ///< The command's type.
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
 * - Entries don't time out. One whose response never arrives stays until
 *   clear().
 *
 * **Threads.** push(), resolve() and clear() can be called from
 * different threads or cores at once: each takes the queue's own lock, held
 * only for the call. The lock is a `std::mutex` on PC, a FreeRTOS critical
 * section (spinlock) on ESP32, and interrupts briefly switched off on other
 * microcontrollers. isEmpty(), isFull() and size() read without the lock, so
 * their answer may be out of date by the time you act on it.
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

#ifdef OPX_FRAMEWORK_ARDUINO
#if OPX_HAS_FREERTOS
  portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
  void lock() { taskENTER_CRITICAL(&mux); }
  void unlock() { taskEXIT_CRITICAL(&mux); }
#elif OPX_TARGET_AVR
  uint8_t savedSREG = 0;
  void lock() {
    savedSREG = SREG;
    cli();
  }
  void unlock() { SREG = savedSREG; }
#else
  void lock() { noInterrupts(); }
  void unlock() { interrupts(); }
#endif
#else
  std::mutex mtx;
  void lock() { mtx.lock(); }
  void unlock() { mtx.unlock(); }
#endif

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
      LOG(LogLevel::OP_WARNING,
          "PendingAckQueue is full, cannot track command");
      unlock();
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
        for (uint8_t j = i; j < count - 1; j++) {
          uint8_t current = (head + j) % CAPACITY;
          uint8_t next = (head + j + 1) % CAPACITY;
          buffer[current] = buffer[next];
        }
        tail = (tail == 0) ? CAPACITY - 1 : tail - 1;
        count--;
        unlock();
        return true;
      }
    }
    unlock();
    return false;
  }

  /// @brief Returns whether no command is waiting for its acknowledgement.
  /// @return true if it is empty.
  bool isEmpty() const { return count == 0; }
  /// @brief Returns how many commands are waiting for their acknowledgement.
  /// @return The number of entries, from 0 to CAPACITY.
  uint8_t size() const { return count; }
  /// @brief Returns whether the queue holds CAPACITY entries.
  /// @return true if the next push() will be refused.
  bool isFull() const { return count == CAPACITY; }

  /// @brief Stops tracking every command.
  void clear() {
    lock();
    head = tail = count = 0;
    unlock();
  }
};
