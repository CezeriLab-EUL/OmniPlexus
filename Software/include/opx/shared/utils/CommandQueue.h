//
// Created by dunamis on 25/02/2026.
//

#pragma once

#include "autogen/shared/GeneratedConfig.h"
#include "opx/shared/core/Config.h"
#include "opx/shared/types/ProtocolTypes.h" // IWYU pragma: keep
#include "opx/shared/utils/Logger.h"

#ifdef OPX_TARGET_PC
#include <mutex>
#endif

/**
 * @brief Holds one received command, still packed, with where it came from.
 *
 * IEncoder::extractCommandPayload() fills `bytes`, `size` and `seqNum`;
 * CommandPacker::unpack() later turns `bytes` into a Command.
 */
struct PackedCommand {
  /// The packed command: its commandType followed by its parameters.
  /// MAX_PACKED_COMMAND_SIZE is generated from your manifests, so every
  /// command fits.
  uint8_t bytes[MAX_PACKED_COMMAND_SIZE];
  uint8_t size;              ///< Number of bytes used in `bytes`.
  uint8_t seqNum;            ///< The command's sequence number.
  uint8_t sourceTransportID; ///< ID of the transport it arrived on.
};

/**
 * @brief Holds received commands, in order, until the application's loop
 *        handles them.
 *
 * Used by CommunicationManager; you don't normally create one. Commands
 * arrive on the listen thread or task, which push()es them here.
 * CommunicationManager::processCommands() pop()s them and calls the command
 * callback, so commands are handled on the thread that calls it. With
 * OpxDevice, that is `loop()` through OpxDevice::update(); with OpxSession,
 * its processing thread.
 *
 * - It holds `COMMAND_QUEUE_CAPACITY` commands (Config.h). Each entry is a
 *   PackedCommand.
 * - When it's full, push() drops the oldest command, logs a warning, and
 *   stores the new one.
 *
 * **Threads.** push(), pop() and clear() can be called from
 * different threads or cores at once: each takes the queue's own lock, held
 * only for the call. The lock is a `std::mutex` on PC, a FreeRTOS critical
 * section (spinlock) on ESP32, and interrupts briefly switched off on other
 * microcontrollers. isEmpty(), isFull() and size() take the lock too, but
 * another thread can change the queue right after, so their answer may be
 * out of date by the time you act on it.
 *
 * @keywords FIFO, ring buffer, overflow, drop oldest, deferred handling
 */
class CommandQueue {
public:
  /// Number of commands it holds: `COMMAND_QUEUE_CAPACITY` (Config.h).
  static constexpr uint8_t CAPACITY = COMMAND_QUEUE_CAPACITY;

private:
  PackedCommand buffer[CAPACITY];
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
  CommandQueue() = default;

  /// @brief Adds a command at the end; if the queue is full, first drops the
  ///        oldest command and logs a warning.
  /// @param cmd The command, copied into the queue.
  void push(const PackedCommand &cmd) {
    lock();
    const bool droppedOldest = (count == CAPACITY);
    if (droppedOldest) {
      head = (head + 1) % CAPACITY;
      count--;
    }
    buffer[tail] = cmd;
    tail = (tail + 1) % CAPACITY;
    count++;
    unlock();
    // Logged after unlock(): never log inside the critical section.
    if (droppedOldest) {
      LOG(LogLevel::OP_WARNING,
          "CommandQueue is full, dropping oldest command.");
    }
  }

  /// @brief Removes the oldest command.
  /// @param cmdOut Receives the command.
  /// @return true if a command was removed; false if the queue was empty.
  bool pop(PackedCommand &cmdOut) {
    lock();
    if (count == 0) {
      unlock();
      return false;
    }

    cmdOut = buffer[head];
    head = (head + 1) % CAPACITY;
    count--;
    unlock();
    return true;
  }

  /// @brief Returns whether the queue holds no commands.
  /// @return true if it is empty.
  bool isEmpty() const {
    lock();
    const bool empty = (count == 0);
    unlock();
    return empty;
  }

  /// @brief Returns whether the queue holds CAPACITY commands.
  /// @return true if the next push() will drop the oldest command.
  bool isFull() const {
    lock();
    const bool full = (count == CAPACITY);
    unlock();
    return full;
  }

  /// @brief Returns how many commands the queue holds.
  /// @return The number of commands, from 0 to CAPACITY.
  uint8_t size() const {
    lock();
    const uint8_t n = count;
    unlock();
    return n;
  }

  /// @brief Discards every queued command.
  void clear() {
    lock();
    head = tail = count = 0;
    unlock();
  }
};
