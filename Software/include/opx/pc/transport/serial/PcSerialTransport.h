//
// Created by dunamis on 25/02/2026.
//

#pragma once

#include "opx/shared/core/Config.h" // IWYU pragma: keep

#ifndef OPX_TARGET_EMBEDDED

#include "opx/shared/transport/AbstractTransport.h"
#include <memory>
#include <string>

/**
 * @brief Exchanges data between this PC program and one device over a serial
 *        port.
 *
 * Use it for a board connected by USB, through a USB-to-serial adapter, or
 * to a hardware UART. The constructor opens the port at the given baud rate
 * with 8 data bits, no parity, 1 stop bit and no flow control (8N1); the
 * device must use the same baud rate.
 *
 * Port names depend on the operating system:
 * - Windows: a COM port name such as "COM3"; COM10 and above work as well.
 * - Linux: "/dev/ttyUSB0" for most USB-to-serial adapters, "/dev/ttyACM0"
 *   for boards with native USB. Opening the port needs permission, usually
 *   membership of the dialout group.
 * - macOS: a name such as "/dev/cu.usbserial-1410". Use the /dev/cu. name
 *   rather than the matching /dev/tty. one.
 *
 * Call accumulate() regularly: received bytes are read there, without
 * blocking. There is no reconnect: if the device is unplugged, send()
 * returns false and nothing more is received, until you create a new
 * transport.
 *
 * Many boards, such as the Arduino Uno and most ESP32 boards, restart when
 * the port is opened, so frames sent to them in the first moments may be
 * lost.
 *
 * @keywords COM port, USB, UART, baud rate, tty
 */
class PcSerialTransport : public AbstractTransport {
private:
  // The Boost.Asio port lives in Impl (defined in PcSerialTransport.cpp), so
  // this header does not include Boost or <windows.h>.
  struct Impl;
  std::unique_ptr<Impl> impl;

  uint8_t stagingBuffer[ProtocolConstants::MAX_FRAME_SIZE];
  uint16_t stagingHead = 0;
  uint16_t stagingTail = 0;

public:
  /**
   * @brief Opens the serial port and sets it to the given baud rate, 8N1.
   *
   * @param portName Port to open, such as "COM3" on Windows, "/dev/ttyUSB0"
   *                 on Linux or "/dev/cu.usbserial-1410" on macOS.
   * @param baudRate Baud rate, such as 115200. It must match the device.
   * @throws boost::system::system_error if the port cannot be opened or
   *         configured: for example it doesn't exist, you don't have
   *         permission, another program has it open (on Windows), or the
   *         baud rate is rejected.
   */
  PcSerialTransport(const std::string &portName, uint32_t baudRate);

  /**
   * @brief Closes the serial port if it is open.
   */
  ~PcSerialTransport() override;

  /**
   * @brief Writes a frame to the serial port, blocking until done.
   *
   * @param data The frame to send.
   * @return true if every byte was written; false on a write error, such as
   *         when the device has been unplugged.
   */
  bool send(const SerializedData &data) override;

protected:
  /**
   * @brief Returns how many received bytes can be read with readByte().
   *
   * @return Number of bytes available; 0 if none or on a read error.
   *
   * @internal
   * Returns the bytes left in the staging buffer if there are any. Otherwise
   * asks the OS how many bytes are waiting and reads up to one frame's worth
   * into the staging buffer without blocking.
   */
  uint16_t bytesAvailable() override;

  /**
   * @brief Returns the next received byte.
   *
   * Only call this after bytesAvailable() has returned a non-zero count.
   *
   * @return The next received byte.
   *
   * @internal
   * Reads from the staging buffer that bytesAvailable() filled.
   */
  uint8_t readByte() override { return stagingBuffer[stagingHead++]; }
};
#endif
