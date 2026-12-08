//
// Created by dunamis on 30/04/2026.
//

#pragma once

/**
 * @brief Lets OmniPlexus guard its send and receive paths against concurrent
 *        use, on any platform.
 *
 * CommunicationManager holds one lock while sending and a second one while
 * listening for incoming frames. Two threads therefore can't send at the same
 * time and race on a transport's buffers (a race condition), but one thread
 * can send while another listens.
 *
 * OmniPlexus picks an implementation for each platform: StdMutex (a
 * std::mutex) on PC hosts, FreeRtosMutex on ESP32, and NullMutex (no
 * locking) on single-threaded microcontrollers.
 *
 * What an implementation must provide:
 * - lock() blocks until the calling thread holds the lock.
 * - unlock() releases it, and is only called by the thread that holds it.
 * - It doesn't have to be recursive: OmniPlexus never locks the same mutex
 *   twice from one thread without unlocking it in between.
 *
 * @keywords thread-safe, lock, std::mutex, FreeRTOS, race condition
 */
class IMutex {
public:
  /// Virtual, so an implementation can be deleted through an IMutex pointer.
  virtual ~IMutex() = default;

  /// Blocks until the calling thread holds the lock.
  virtual void lock() = 0;

  /// Releases the lock held by the calling thread.
  virtual void unlock() = 0;
};
