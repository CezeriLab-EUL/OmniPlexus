# Contributing to OmniPlexus

Thank you for your interest in contributing to OmniPlexus. We welcome contributions of all kinds — bug reports, documentation improvements, tests, firmware, C++ library code, hardware schematics, and mechanical CAD designs. This document explains the standard contribution process and the project-specific rules you must follow.

---

## Table of Contents

1. [Licensing and Developer Certificate of Origin](#1-licensing-and-developer-certificate-of-origin)
2. [Attribution](#2-attribution)
3. [Naming Conventions](#3-naming-conventions)
4. [Documentation Standards (Doxygen)](#4-documentation-standards-doxygen)
5. [Coding Style and Formatting](#5-coding-style-and-formatting)
6. [How to Contribute](#6-how-to-contribute)
7. [Pull Request Guidelines](#7-pull-request-guidelines)
8. [Tests and Continuous Integration](#8-tests-and-continuous-integration)
9. [Security Issues](#9-security-issues)
10. [Code of Conduct](#10-code-of-conduct)

---

## 1. Licensing and Developer Certificate of Origin

Unlike some projects, we do not require you to assign or transfer copyright ownership to a central entity. You retain full ownership of your original work.

However, by submitting a Pull Request or patch to OmniPlexus, you certify that:

- You have the legal right to contribute the code or hardware design under the terms below, and
- You grant the project maintainers a perpetual, worldwide, non-exclusive, royalty-free, irrevocable license to reproduce, prepare derivative works of, publicly display, perform, and distribute your contribution under the project's open licenses.

Contributions are licensed as follows:

| Contribution Type | License |
|---|---|
| Software (C++, firmware, APIs, tooling) | [Mozilla Public License 2.0 (MPL-2.0)](https://www.mozilla.org/en-US/MPL/2.0/) |
| Hardware (PCB, mechanical CAD, OpenSCAD) | [CERN Open Hardware Licence v2 – Weakly Reciprocal (CERN-OHL-W)](https://ohwr.org/cern_ohl_w_v2.txt) |

By submitting a contribution, you acknowledge and agree to these terms. This ensures OmniPlexus can remain open and independently sustainable.

---

## 2. Attribution

We maintain a public record of all contributors. Unless you explicitly request otherwise in writing, your GitHub username and any name associated with your commits will appear in the project history and contributor lists.

---

## 3. Naming Conventions

### Software (C++)

| Scope | Convention | Example |
|---|---|---|
| Classes and structs | `PascalCase` | `CommunicationManager`, `BinaryEncoder`, `TaggedFrame` |
| Interface classes | `I` prefix + `PascalCase` | `ITransport`, `IEncoder`, `IMutex` |
| Namespaces | `PascalCase` | `ProtocolConstants` |
| Public and private methods | `camelCase` | `sendCommand()`, `beginSerial()`, `hasCompleteFrame()` |
| `using` type aliases | `PascalCase` | `CommandHandler`, `TelemetryCallback` |
| `enum class` type names | `PascalCase` | `FrameType`, `LogLevel`, `ResponseStatus` |
| `enum class` values | `UPPER_SNAKE_CASE` | `OP_WARNING`, `UNKNOWN_COMMAND_TYPE` |
| Local variables and member variables | `camelCase`, no leading underscore | `frameBuffer`, `heartbeatTimeoutMs`, `retryCount` |
| Preprocessor macros and compile-time constants | `UPPER_SNAKE_CASE` | `OPX_MAX_DEVICES`, `MAX_TRANSPORTS` |

### Hardware (OpenSCAD)

Parameterized variables in OpenSCAD scripts must use `snake_case` for readability and consistency with OpenSCAD community conventions. Private or internal identifiers may follow project or language idioms, but consistency within the same file is required.

---

## 4. Documentation Standards (Doxygen)

Every public C++ class and function **must** be documented using Doxygen-style comments. At minimum, documentation must include:

- A brief description of the purpose.
- Descriptions of parameters and return values (unless clearly self-explanatory from the description).
- Any relevant side effects, ownership rules, thread-safety notes, or important invariants.

### Block Comment Style (preferred for C++)

```cpp
/**
 * @brief Calculates the required torque for the specified joint.
 *
 * @param[in] mass The mass of the attached load in kilograms.
 * @return The required torque in Newton-meters.
 */
float calculateTorque(float mass);
```

### Triple-Slash Style (acceptable alternative)

```cpp
/// @brief Calculates the required torque for the specified joint.
/// @param[in] mass The mass of the attached load in kilograms.
/// @return The required torque in Newton-meters.
float calculateTorque(float mass);
```

### Class-Level Documentation

Class declarations must include a Doxygen summary and any important usage or safety remarks.

```cpp
/**
 * @brief Manages the master I²C bus for the sensor array.
 *
 * @note This class is not thread-safe. Callers are responsible
 *       for acquiring the appropriate mutex before use.
 */
class SensorBus { /* ... */ };
```

### Documentation comments

- **Classes and functions:** use a `/** @brief ... */` block. Add `@param` for each parameter, `@return` for the return value and `@throws` for each exception the function can throw, wherever they apply.
- **Data members:** use a `///<` comment after the member, on the same line.
- **What to document:** every public class, function and member. Documenting private ones is optional.

```cpp
/**
 * @brief Opens and configures the serial port.
 *
 * @param portName Port to open, e.g. "COM3" or "/dev/ttyUSB0".
 * @param baudRate Baud rate, e.g. 115200.
 * @throws boost::system::system_error if the port cannot be opened.
 */
PcSerialTransport(const std::string &portName, uint32_t baudRate);

uint16_t heartbeatTimeoutMs = 3000; ///< Time without a heartbeat before the link counts as lost.
```

**Write for users of the entity.** `/** ... */` comments are published in the API documentation, so write them for people *using* the class or function: what it does, how to call it, and what to expect (errors, threading, timing, reconnects). Notes for contributors, such as how it works inside or why it is built that way, go in plain `//` comments in the code, or after `@internal` at the end of the doc comment. Doxygen leaves everything after `@internal` out of the published docs.

**Read the implementation first.** Before writing a `@brief` or `@keywords`, read the code the entity runs, not just its declaration, so the comment describes what it really does.

**`@brief`:** start with a verb and say what the entity does *for the user*, not how it works inside.

- Good: "Sends commands to devices and waits for their replies."
- Bad: "Manages the command queue and ACK tracking."

**`@keywords`:** a comma-separated list of words a user might search for that aren't already in the brief. It renders as a "Keywords:" paragraph on the entity's page, and tools can read it from Doxygen's XML output.

- Required on public classes.
- Optional on functions. Add it when users would likely search for the function by another name.
- Use 3 to 6 keywords.
- Each keyword answers "what would someone type when they need this?", such as a synonym, the hardware it's used with, or the task it solves ("reconnect", "ESP32").
- Each keyword must be justified by the description: a reader should see from the comment why it applies. If the link isn't visible there, either extend the description or drop the keyword.
- No generic words that would match half the API, such as "class", "C++", "network" or "library".

A complete example with both:

```cpp
/**
 * @brief Drives a DC motor at a set speed and direction.
 *
 * Sends a PWM signal to an H-bridge motor driver, so the motor can run
 * forward or in reverse. Speed changes ramp over rampTimeMs instead of
 * jumping (a soft start), which limits current spikes.
 *
 * @keywords PWM, H-bridge, reverse, soft start
 */
class MotorController {
public:
  /**
   * @brief Sets the target speed, ramping to it from the current speed.
   *
   * @param percent Speed from -100 (full reverse) to 100 (full forward).
   *        Values outside that range are clamped.
   */
  void setSpeed(int8_t percent);

  uint16_t rampTimeMs = 200; ///< Time to go from stop to full speed.
};
```

### Building the documentation

The API documentation is generated with [Doxygen](https://www.doxygen.nl/). Diagrams (class inheritance and include graphs) also need [Graphviz](https://graphviz.org/); without it, the pages are generated without diagrams.

Build it with the CMake `docs` target:

```bash
cmake --build <build folder> --target docs
```

or run Doxygen directly from the `Software/` folder. The output folder is set with the `OPX_DOCS_DIR` environment variable, and it must exist first:

```bash
mkdir -p build/docs && OPX_DOCS_DIR=build/docs doxygen docs/Doxyfile
```

- The HTML output goes to `<build folder>/docs/html/` (open `index.html`). For a manual run as above, that's `Software/build/docs/html/`.
- Warnings, including every public entity that is still undocumented, go to `<build folder>/docs/doxygen-warnings.log`. Check it for your changes before opening a PR.
- The `docs` target only exists if CMake found Doxygen when you configured. If you install Doxygen later, configure again.

### Examples

If your contribution introduces a new API, add a corresponding example to the `examples/` directory. Examples should be extensively commented so they can serve as a learning resource.

---

## 5. Coding Style and Formatting

OmniPlexus targets both PC and resource-constrained embedded platforms (ESP32, STM32, Arduino/AVR). Code must respect the following rules.

### Fixed-Width Integer Types

Always use `<cstdint>` types. Never use bare language primitives where width matters.

```cpp
// Correct
uint16_t commandId;
int32_t  motorSpeed;

// Incorrect
unsigned short commandId;
int            motorSpeed;
```

### Const Correctness

Mark any value, reference, or pointer that must not change as `const`.

```cpp
void processFrame(const uint8_t* data, uint16_t length);
```

### No Heap Allocation in the Main Loop

Pre-allocate all objects during initialization. Do not call `new` or `delete` (or `malloc` / `free`) while the robot is actively running. Heap fragmentation on microcontrollers leads to silent crashes.

### Hardware Abstraction

Library code must never call platform APIs (`Serial`, `WiFi`, HAL drivers, etc.) directly. All I/O must go through the `ITransport` interface so the library remains portable across targets.

### Memory Layout

Structs shared across the wire must be annotated with `#pragma pack(1)` to guarantee binary compatibility between processors with different alignment requirements (e.g., a 64-bit PC and a 32-bit STM32).

```cpp
#pragma pack(push, 1)
struct CommandFrame {
    uint16_t commandType;
    float    w, x, y, z;
    int16_t  s, t, u, v;
};
#pragma pack(pop)
```

### Formatting

Follow the style of the file you are editing. If a `.clang-format` or `.editorconfig` file is present in the repository, run the formatter before committing. Do not reformat unrelated code in your PR — it makes diffs harder to review.

---

## 6. How to Contribute

1. **Fork** the repository and create a branch with a descriptive name:
   - `feature/wifi-transport-reconnect`
   - `fix/crc8-overflow-avr`
   - `docs/update-discovery-protocol`

2. **Implement** your change, following the naming, documentation, and coding rules in this document.

3. **Test** your change. For firmware, verify on real hardware where possible. For hardware designs, ensure KiCad DRC/ERC checks or CAD interference analyses pass before submitting.

4. **Run** any formatters and linters locally and confirm they pass.

5. **Commit** with a clear, descriptive message:
   ```
   fix(transport): handle TCP reconnect after timeout on PC side
   ```

6. **Push** your branch to your fork and **open a Pull Request** against the `main` branch of the OmniPlexus repository. Include a description of the change, the motivation, and references to any relevant issues. Attach screenshots, terminal logs, or CAD renders where they help reviewers.

---

## 7. Pull Request Guidelines

- **One logical change per PR.** Atomic PRs are faster to review and easier to revert if needed.
- **Describe the problem, the solution, and alternatives considered.**
- **Reference related issues** (e.g., `Fixes #123`, `Closes #456`).
- **Ensure CI passes** on all checks before requesting a review.
- **Do not mix formatting changes with functional changes.** If you need to reformat a file, do it in a separate, dedicated commit or PR.

---

## 8. Tests and Continuous Integration

Any contribution that changes behavior must include tests — unit tests where the logic can be isolated, or documented manual hardware test procedures where it cannot. New tests must pass both locally and in CI before a PR can be merged.

If your change requires a modification to the CI configuration (e.g., adding a new embedded target toolchain), explain the rationale clearly in the PR description.

---

## 9. Security Issues

If you discover a security vulnerability, **do not open a public issue.** Contact the maintainers privately using the security contact listed in the repository settings so we can investigate and coordinate responsible disclosure before any public announcement.

---

## 10. Code of Conduct

By participating in this project, you agree to abide by the project's Code of Conduct. Please see `CODE_OF_CONDUCT.md` for details. If no such file exists, follow common standards of respect and professionalism: be constructive, be inclusive, and assume good faith.

---

## Thank You

Your contributions make OmniPlexus better for every developer who builds on it. We appreciate the time you invest in improving the framework.

— *The OmniPlexus Maintainers*
