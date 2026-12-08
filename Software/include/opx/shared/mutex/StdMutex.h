//
// Created by dunamis on 30/04/2026.
//

#pragma once
#include "opx/shared/core/Config.h"

#ifndef OPX_FRAMEWORK_ARDUINO
#include <mutex>
#include "opx/shared/interfaces/IMutex.h"

/**
 * @brief Locks with a standard C++ std::mutex, for OmniPlexus on PC hosts.
 *
 * OpxSession uses two of these, because it listens on a background thread
 * while your program sends from its own threads; they keep sending
 * thread-safe on desktop hosts such as Windows and Linux.
 *
 * It is not recursive, and it can't be copied or moved. The header doesn't
 * declare it in Arduino builds (OPX_FRAMEWORK_ARDUINO).
 *
 * @keywords thread-safe, desktop, Windows, Linux, background thread
 */
class StdMutex : public IMutex {
  std::mutex mutex;

public:
  /// Blocks until the calling thread holds the lock.
  void lock() override { mutex.lock(); }

  /// Releases the lock held by the calling thread.
  void unlock() override { mutex.unlock(); }
};
#endif
