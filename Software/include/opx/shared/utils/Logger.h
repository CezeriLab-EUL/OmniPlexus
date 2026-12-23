//
// Created by dunamis on 26/01/2026.
//

/**
 * @file
 * @brief Declares Logger, LogLevel and the LOG macro, through which
 *        OmniPlexus reports errors and warnings.
 *
 * OmniPlexus reports problems, such as a CRC mismatch, a full queue or a
 * transport that can't connect, by calling `LOG(level, message)`. LOG passes
 * the message to Logger::log(), which hands it to the callback installed with
 * Logger::setCallback(). With no callback, messages are discarded. Each
 * message is a short fixed string without a trailing newline.
 *
 * On Arduino, `ArduinoLogger::begin(baudRate)` (in `Opx.h`) starts `Serial`
 * and installs a callback that prints each message on its own line, after a
 * level prefix such as `[ERROR]`.
 *
 * `LOGGING_ENABLED` (Config.h) switches logging on or off for the whole
 * build. It is 1 by default and 0 on constrained targets (AVR, CH32). When it
 * is 0, LOG compiles to nothing and its arguments aren't evaluated, and
 * setCallback() and log() do nothing, so your own Logger::log() calls are
 * dropped too. Change it with a compiler flag, as described in Config.h.
 *
 * Every level is passed to the callback, including LogLevel::OP_DEBUG;
 * filter in the callback if you want fewer messages.
 *
 * **Threads and cores.** LOG can be called from several threads or cores at
 * once. On ESP32, for example, both the listen task (core 0) and `loop()`
 * (core 1) log. Logger takes no lock, so:
 * - the callback can run on several threads at the same time, and must be
 *   safe for that;
 * - the callback may block, for example on a serial port or a lock of its
 *   own: OmniPlexus never logs inside a critical section (with interrupts
 *   off), though it may log while holding one of its own mutexes, which
 *   delays other OmniPlexus calls until the callback returns;
 * - for the same reason, the callback must not call OmniPlexus's send or
 *   listen functions (for example to send the message over a transport):
 *   those locks aren't recursive, so that call would deadlock;
 * - install the callback once, before OmniPlexus starts, not while it runs.
 */
#pragma once

#include "opx/shared/core/Config.h"

/// @brief Severity of a log message, passed to the Logger callback.
enum class LogLevel {
  OP_DEBUG,   ///< Detail for tracing what OmniPlexus does.
  OP_INFO,    ///< A normal event worth noting.
  OP_WARNING, ///< Something unexpected that OmniPlexus recovered from.
  OP_ERROR    ///< An operation failed, or a received frame was dropped.
};

/**
 * @brief Passes OmniPlexus's log messages to a function you provide.
 *
 * The messages are error messages, warnings, and informational and debug
 * output. Install the function once with setCallback(), usually during
 * setup, for example to print messages to a serial console or write them to
 * a log file. Its static functions can be called from anywhere; there is no
 * object to create. See Logger.h for when logging is compiled out and for the
 * rules the callback must follow on multi-threaded targets.
 *
 * @keywords error messages, debug output, serial console, print, log file
 */
class Logger {
public:
  /// Function that receives each log message. `message` is only valid during
  /// the call.
  using LogCallback = void (*)(LogLevel level, const char *message);

#if LOGGING_ENABLED
  /// @brief Installs the function that receives log messages.
  /// @param cb The function, or nullptr to discard messages. Replaces any
  ///        previous one.
  static void setCallback(LogCallback cb) { getCallback() = cb; }

  /// @brief Passes a message to the installed callback, if there is one.
  ///
  /// OmniPlexus calls it through the LOG macro; you can call it too.
  /// @param level The message's severity.
  /// @param message The message text.
  static void log(LogLevel level, const char *message) {
    if (getCallback())
      getCallback()(level, message);
  }

private:
  static LogCallback &getCallback() {
    static LogCallback instance = nullptr;
    return instance;
  }
#else
  // Logging compiled out (LOGGING_ENABLED is 0): both do nothing.
  /// @cond
  static void setCallback(LogCallback) {}
  static void log(LogLevel, const char *) {}
  /// @endcond
#endif
};

#if LOGGING_ENABLED
#define LOG(level, msg) Logger::log(level, msg)
#else
#define LOG(level, msg) ((void)0)
#endif
