//
// Created by dunamis on 25/02/2026.
//

#pragma once

#include "opx/shared/core/Config.h" // IWYU pragma: keep

#ifdef OPX_FRAMEWORK_ARDUINO
#include "opx/shared/transport/AbstractTransport.h"
#include "opx/shared/types/ProtocolTypes.h"
#include <Arduino.h>

/**
 * @brief Exchanges data between this board and one device or PC over a
 *        serial port.
 *
 * Works with any Arduino serial object: the USB serial port `Serial`, a
 * hardware UART such as `Serial1` or `Serial2`, or a software serial port.
 * You don't normally create it yourself: OpxDevice::beginSerial() creates
 * it, opens the port with begin() and registers it.
 *
 * begin() passes only the baud rate, so the port opens with its default
 * pins and settings, which on the usual Arduino cores is 8 data bits, no
 * parity and 1 stop bit (8N1), the same as PcSerialTransport. The other end
 * must use the same baud rate.
 *
 * Received bytes are read when OmniPlexus calls accumulate(): from
 * OpxDevice::update() in `loop()`, or on an ESP32 from OmniPlexus's listen
 * task (core 0) once a TCP or HTTP server, or a TCP client, has started it.
 * Reading never blocks.
 *
 * Differences from PcSerialTransport: you pass in the serial object instead
 * of a port name, and nothing reports a port that is missing or fails to
 * open. As on the PC, there is no reconnect.
 *
 * @tparam SerialType The serial class. It needs `begin(baud)`,
 *         `write(const uint8_t *, size_t)`, `available()` and `read()`, as
 *         Arduino's serial classes have: `HardwareSerial`, the USB CDC
 *         serial classes of boards with native USB, `SoftwareSerial`, and
 *         EspSoftwareSerial's `SoftwareSerial` on the ESP32.
 *
 * @keywords UART, HardwareSerial, SoftwareSerial, USB, baud rate
 */
template <typename SerialType>
class ArduinoSerialTransport : public AbstractTransport {
private:
  SerialType &serial;
  uint32_t baudRate;

public:
  /**
   * @brief Wraps a serial object, without opening the port yet.
   *
   * @param serial The serial object, such as `Serial1`. The transport keeps
   *               a reference, so it must outlive the transport.
   * @param baudRate Baud rate begin() opens the port at, such as 115200.
   */
  ArduinoSerialTransport(SerialType &serial, uint32_t baudRate)
      : serial(serial), baudRate(baudRate) {}

  /**
   * @brief Opens the serial port at the baud rate given to the constructor.
   *
   * OpxDevice::beginSerial() calls it. Call it yourself only if you created
   * the transport directly, for example to register it with
   * OpxDevice::addRawTransport().
   */
  void begin() { serial.begin(baudRate); }

  /**
   * @brief Writes a frame to the serial port.
   *
   * On most cores this blocks until the bytes fit in the serial object's
   * transmit buffer.
   *
   * @param data The frame to send.
   * @return true if the serial object accepted every byte; false otherwise.
   */
  bool send(const SerializedData &data) override {
    const size_t bytesWritten = serial.write(data.data, data.size);
    return bytesWritten == data.size;
  }

protected:
  /**
   * @brief Returns how many received bytes can be read with readByte().
   *
   * @return The serial object's available() count; 0 if none.
   */
  uint16_t bytesAvailable() override {
    const int available = serial.available();
    return (available > 0) ? static_cast<uint16_t>(available) : 0;
  }

  /**
   * @brief Returns the next received byte.
   *
   * Only call this after bytesAvailable() has returned a non-zero count.
   *
   * @return The next received byte; 0 if the serial object had none.
   */
  uint8_t readByte() override {
    const int byte = serial.read();
    return (byte >= 0) ? static_cast<uint8_t>(byte) : 0;
  }
};
#endif