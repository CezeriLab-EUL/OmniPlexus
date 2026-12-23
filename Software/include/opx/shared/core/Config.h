/**
 * @file
 * @brief Detects the target platform and sets OmniPlexus's build options and
 *        fixed capacities.
 *
 * Every OmniPlexus header includes this file. Its macros don't appear in this
 * reference, so they are all described here. It also declares the function
 * used to detect a configuration mismatch (see "Detecting a mismatch").
 *
 * @par Target detection
 * These macros are set from the compiler's own defines; never define them
 * yourself. Each one is either defined as 1 or not defined at all, so `#if`
 * and `#ifdef` both work.
 *
 * - **ESP32 with Arduino** (`ARDUINO` and `ESP32`): `OPX_TARGET_ESP32`,
 *   `OPX_HAS_FREERTOS`, `OPX_HAS_WIFI`, `OPX_HAS_HTTP`, `OPX_HAS_SERIAL`.
 * - **AVR with Arduino** (`ARDUINO` and `__AVR__`): `OPX_TARGET_AVR`,
 *   `OPX_HAS_SERIAL`, `OPX_CONSTRAINED`.
 * - **CH32 with Arduino** (`ARDUINO` and `__riscv`): `OPX_TARGET_CH32`,
 *   `OPX_HAS_SERIAL`, `OPX_CONSTRAINED`.
 * - **STM32 with Arduino** (`ARDUINO` and `STM32`): `OPX_TARGET_STM32`,
 *   `OPX_HAS_SERIAL`.
 * - **Other Arduino boards** (`ARDUINO`): `OPX_TARGET_ARDUINO_GENERIC`,
 *   `OPX_HAS_SERIAL`.
 * - **STM32 without Arduino** (`STM32`): `OPX_TARGET_STM32`,
 *   `OPX_HAS_SERIAL`, `OPX_TARGET_EMBEDDED`.
 * - **PC** (none of the above): `OPX_TARGET_PC`, `OPX_HAS_WIFI`,
 *   `OPX_HAS_HTTP`, `OPX_HAS_SERIAL`.
 *
 * - Every Arduino build also defines `OPX_FRAMEWORK_ARDUINO` and
 *   `OPX_TARGET_EMBEDDED`.
 * - `OPX_TARGET_EMBEDDED` marks a microcontroller build. The PC transports
 *   and OpxSession are left out of it.
 * - `OPX_CONSTRAINED` marks a target with little RAM. It gets the smaller
 *   default capacities below, and logging is off by default.
 * - `OPX_HAS_*` says what the platform offers: FreeRTOS, WiFi, HTTP, serial.
 * - On STM32, `OPX_TARGET_STM32F4xx` or `OPX_TARGET_STM32F1xx` is also
 *   defined when the core defines `STM32F4xx` or `STM32F1xx`.
 *
 * @par CDnC options
 * `OPX_CDNC_MASTER` and `OPX_CDNC_SLAVE` make the device a CDnC bus master
 * or slave, and add OpxDevice's CDnC functions. `OPX_HAS_CDNC` makes `Opx.h`
 * include the CDnC headers. All three default to 0. Unlike the target macros,
 * they are always defined, as 0 or 1, so test them with `#if`: `#ifdef` is
 * always true. Set them as build flags, as described under "Changing a
 * value".
 *
 * @par Capacities
 * OmniPlexus allocates no memory while running, so these fixed sizes are set
 * at build time. Each must be between 1 and 255; anything else stops the
 * build with an error.
 *
 * Defaults are given as constrained / other targets.
 *
 * - `MAX_TRANSPORTS` (2 / 4): transports one OpxDevice or OpxSession can
 *   have open at once (TransportManager).
 * - `MAX_FORWARDING_PAIRS` (2 / 4): transport pairs an OpxDevice forwards
 *   frames between (OpxDevice::forwardBetween()).
 * - `COMMAND_QUEUE_CAPACITY` (2 / 8): received commands waiting to be
 *   handled (CommandQueue). When it's full, the oldest is dropped.
 * - `PENDING_ACK_CAPACITY` (2 / 8): sent commands still waiting for their
 *   acknowledgement (PendingAckQueue), and also received responses waiting
 *   to be handled (ResponseQueue).
 * - `MAX_TELEMETRY_SOURCES` (8 / 16): telemetry sources a TelemetryManager
 *   tracks.
 * - `MAX_SETTINGS` (8 / 16): settings a SettingsManager holds.
 * - `MAX_DISCOVERED_DEVICES` (4 / 4): devices a DeviceRegistry tracks.
 *
 * When a limit is reached, adding one more fails and logs an error, except
 * where the list says otherwise.
 *
 * @par Acknowledgement timeout
 * `ACK_TIMEOUT_MS` (default 1000) is how long, in milliseconds, a command
 * sent with an acknowledgement request waits for its response. After that,
 * CommunicationManager stops waiting and reports it to the response callback
 * with ProtocolConstants::ResponseStatus::TIMEOUT. It is a 32-bit value.
 *
 * @par Logging
 * `LOGGING_ENABLED` is 0 on constrained targets and 1 otherwise; see
 * Logger.h. `DEBUG_ENABLED` is set alongside it but not used.
 *
 * @par Changing a value
 * Set every option above as a compiler flag, so that every file in the build
 * sees the same value: your own files and OmniPlexus's own `.cpp` files. Many
 * classes are sized by these values (OpxDevice, OpxSession,
 * CommunicationManager, TransportManager and the managers above). Files that
 * saw different values would disagree about those classes' layout. Nothing
 * reports this at build time; the program misbehaves or crashes when it runs.
 *
 * - **PlatformIO:** add `build_flags = -DMAX_TRANSPORTS=6` to
 *   `platformio.ini`. These flags also apply to libraries.
 * - **Arduino CLI:** pass the flag as a build property:
 *   @code{.sh}
 *   arduino-cli compile \
 *     --build-property "compiler.cpp.extra_flags=-DMAX_TRANSPORTS=6" ...
 *   @endcode
 * - **Arduino IDE:** add the line
 *   `compiler.cpp.extra_flags=-DMAX_TRANSPORTS=6` to a `platform.local.txt`
 *   file next to the board package's `platform.txt`. It then applies to every
 *   sketch built with that board package.
 * - **CMake (PC):** an installed OmniPlexus is built separately from your
 *   app, so set the value in both builds. Configure OmniPlexus with
 *   `-DCMAKE_CXX_FLAGS=-DMAX_TRANSPORTS=6`, and add
 *   `target_compile_definitions(my_app PRIVATE MAX_TRANSPORTS=6)` to your
 *   app. If your project builds OmniPlexus itself (for example with
 *   `add_subdirectory`),
 *   `target_compile_definitions(OmniPlexus PUBLIC MAX_TRANSPORTS=6)` covers
 *   both.
 *
 * A `#define` in your sketch or source file before including OmniPlexus is
 * not enough: it reaches only that file. In particular, the Arduino build
 * compiles library files without the sketch's defines.
 *
 * Values must be plain integer literals, such as `6` or `2000`, not
 * expressions such as `(2 * 1000)`.
 *
 * @par Detecting a mismatch
 * If a file that creates an OpxDevice or OpxSession was built with different
 * values from OmniPlexus's own files, the program fails to link, with an
 * error such as:
 * @code{.unparsed}
 * undefined reference to `opx_config_T6_F4_Q8_A8_S16_V16_D4_L1_W1000'
 * @endcode
 * The name lists the values your file saw, in this order: `MAX_TRANSPORTS`,
 * `MAX_FORWARDING_PAIRS`, `COMMAND_QUEUE_CAPACITY`, `PENDING_ACK_CAPACITY`,
 * `MAX_SETTINGS`, `MAX_TELEMETRY_SOURCES`, `MAX_DISCOVERED_DEVICES`,
 * `LOGGING_ENABLED`, `ACK_TIMEOUT_MS`. Compare it with the values
 * OmniPlexus was built with (the defaults above unless you changed them),
 * and set the differing ones as compiler flags as described above, so that
 * both builds see them; for an installed OmniPlexus, rebuild it with the
 * same flags. The CDnC options aren't checked.
 */
#pragma once

// Auto-detected from compiler defines. Do not set manually.

#if defined(ARDUINO)
#if defined(ESP32)
#define OPX_TARGET_ESP32 1
#define OPX_HAS_FREERTOS 1
#define OPX_HAS_WIFI 1
#define OPX_HAS_HTTP 1
#define OPX_HAS_SERIAL 1
#elif defined(__AVR__)
#define OPX_TARGET_AVR 1
#define OPX_HAS_SERIAL 1
#define OPX_CONSTRAINED 1
#elif defined(__riscv)
#define OPX_TARGET_CH32 1
#define OPX_HAS_SERIAL 1
#define OPX_CONSTRAINED 1
#elif defined(STM32)
#define OPX_TARGET_STM32 1
#ifdef STM32F4xx
#define OPX_TARGET_STM32F4xx 1
#endif
#ifdef STM32F1xx
#define OPX_TARGET_STM32F1xx 1
#endif
#define OPX_HAS_SERIAL 1
#else
#define OPX_TARGET_ARDUINO_GENERIC 1
#define OPX_HAS_SERIAL 1
#endif
#define OPX_FRAMEWORK_ARDUINO 1
#define OPX_TARGET_EMBEDDED 1

#elif defined(STM32)
// Bare-metal STM32 (no Arduino framework)
#define OPX_TARGET_STM32 1
#ifdef STM32F4xx
#define OPX_TARGET_STM32F4xx 1
#endif
#ifdef STM32F1xx
#define OPX_TARGET_STM32F1xx 1
#endif
#define OPX_HAS_SERIAL 1
#define OPX_TARGET_EMBEDDED 1

#else
// PC / host build
#define OPX_TARGET_PC 1
#define OPX_HAS_WIFI 1
#define OPX_HAS_HTTP 1
#define OPX_HAS_SERIAL 1
#endif

// Set these as compiler flags, not with a #define in a source file; see the
// @file comment above.

#ifndef OPX_HAS_CDNC
#define OPX_HAS_CDNC 0
#endif

#ifndef OPX_CDNC_MASTER
#define OPX_CDNC_MASTER 0
#endif

#ifndef OPX_CDNC_SLAVE
#define OPX_CDNC_SLAVE 0
#endif

// Constrained targets get smaller defaults. Override them with compiler
// flags; see the @file comment above.

#ifndef MAX_TELEMETRY_SOURCES
#ifdef OPX_CONSTRAINED
#define MAX_TELEMETRY_SOURCES 8
#else
#define MAX_TELEMETRY_SOURCES 16
#endif
#endif

#ifndef MAX_SETTINGS
#ifdef OPX_CONSTRAINED
#define MAX_SETTINGS 8
#else
#define MAX_SETTINGS 16
#endif
#endif

#ifndef COMMAND_QUEUE_CAPACITY
#ifdef OPX_CONSTRAINED
#define COMMAND_QUEUE_CAPACITY 2
#else
#define COMMAND_QUEUE_CAPACITY 8
#endif
#endif

#ifndef PENDING_ACK_CAPACITY
#ifdef OPX_CONSTRAINED
#define PENDING_ACK_CAPACITY 2
#else
#define PENDING_ACK_CAPACITY 8
#endif
#endif

#ifndef ACK_TIMEOUT_MS
#define ACK_TIMEOUT_MS 1000
#endif

#ifndef MAX_TRANSPORTS
#ifdef OPX_CONSTRAINED
#define MAX_TRANSPORTS 2
#else
#define MAX_TRANSPORTS 4
#endif
#endif

#ifndef MAX_FORWARDING_PAIRS
#ifdef OPX_CONSTRAINED
#define MAX_FORWARDING_PAIRS 2
#else
#define MAX_FORWARDING_PAIRS 4
#endif
#endif

#ifndef MAX_DISCOVERED_DEVICES
#define MAX_DISCOVERED_DEVICES 4
#endif

// Logging

#ifndef LOGGING_ENABLED
#ifdef OPX_CONSTRAINED
#define LOGGING_ENABLED 0
#define DEBUG_ENABLED 0
#else
#define LOGGING_ENABLED 1
#define DEBUG_ENABLED 1
#endif
#endif

// Each capacity is used as a uint8_t count and array size.
#ifdef __cplusplus
static_assert(MAX_TRANSPORTS >= 1 && MAX_TRANSPORTS <= 255,
              "MAX_TRANSPORTS must be between 1 and 255");
static_assert(MAX_FORWARDING_PAIRS >= 1 && MAX_FORWARDING_PAIRS <= 255,
              "MAX_FORWARDING_PAIRS must be between 1 and 255");
static_assert(COMMAND_QUEUE_CAPACITY >= 1 && COMMAND_QUEUE_CAPACITY <= 255,
              "COMMAND_QUEUE_CAPACITY must be between 1 and 255");
static_assert(PENDING_ACK_CAPACITY >= 1 && PENDING_ACK_CAPACITY <= 255,
              "PENDING_ACK_CAPACITY must be between 1 and 255");
static_assert(MAX_TELEMETRY_SOURCES >= 1 && MAX_TELEMETRY_SOURCES <= 255,
              "MAX_TELEMETRY_SOURCES must be between 1 and 255");
static_assert(MAX_SETTINGS >= 1 && MAX_SETTINGS <= 255,
              "MAX_SETTINGS must be between 1 and 255");
static_assert(MAX_DISCOVERED_DEVICES >= 1 && MAX_DISCOVERED_DEVICES <= 255,
              "MAX_DISCOVERED_DEVICES must be between 1 and 255");
#endif

// Link-time configuration check. OPX_CONFIG_CHECK names a function after the
// values above, e.g. opx_config_T4_F4_Q8_A8_S16_V16_D4_L1_W1000 (Transports,
// Forwarding pairs, command Queue, pending Acks, Settings, telemetry
// sources/Values, Devices, Logging, ACK Wait). OmniPlexus's facade .cpp files
// define it with the values they were built with; the OpxDevice and
// OpxSession constructors, inline so they compile with the user's values,
// call it. If the two differ, the program doesn't link. The extra
// OPX_CONFIG_NAME step makes the values, not the macro names, get pasted.
#define OPX_CONFIG_NAME_(t, f, q, a, s, v, d, l, w)                            \
  opx_config_T##t##_F##f##_Q##q##_A##a##_S##s##_V##v##_D##d##_L##l##_W##w
#define OPX_CONFIG_NAME(t, f, q, a, s, v, d, l, w)                             \
  OPX_CONFIG_NAME_(t, f, q, a, s, v, d, l, w)
#define OPX_CONFIG_CHECK                                                       \
  OPX_CONFIG_NAME(MAX_TRANSPORTS, MAX_FORWARDING_PAIRS,                        \
                  COMMAND_QUEUE_CAPACITY, PENDING_ACK_CAPACITY, MAX_SETTINGS,  \
                  MAX_TELEMETRY_SOURCES, MAX_DISCOVERED_DEVICES,               \
                  LOGGING_ENABLED, ACK_TIMEOUT_MS)

/// @cond
#ifdef __cplusplus
extern "C" void OPX_CONFIG_CHECK(void);
#endif
/// @endcond
