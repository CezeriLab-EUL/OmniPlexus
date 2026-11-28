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
 * @brief Serial-port transport for PC hosts (Windows, Linux, macOS).
 *
 * Opens a serial port with the given name and baud rate, using 8 data bits,
 * 1 stop bit, no parity and no flow control. The Boost.Asio port lives in a
 * private Impl struct, so this header does not include Boost or
 * <windows.h>.
 */
class PcSerialTransport : public AbstractTransport {
private:
  struct Impl;
  std::unique_ptr<Impl> impl;

  uint8_t stagingBuffer[ProtocolConstants::MAX_FRAME_SIZE];
  uint16_t stagingHead = 0;
  uint16_t stagingTail = 0;

public:
  /**
   * @brief Opens and configures the serial port.
   *
   * @param portName Port to open, e.g. "COM3" on Windows or "/dev/ttyUSB0"
   *                 on Linux.
   * @param baudRate Baud rate, e.g. 115200.
   * @throws boost::system::system_error if the port cannot be opened or
   *         configured (it does not exist, is already in use, or the
   *         settings are rejected).
   */
  PcSerialTransport(const std::string &portName, uint32_t baudRate);

  /**
   * @brief Closes the serial port if it is open.
   */
  ~PcSerialTransport() override;

  /**
   * @brief Writes a serialized frame to the serial port, blocking until done.
   *
   * @param data The frame to send.
   * @return true if every byte was written; false on a write error or a
   *         short write.
   */
  bool send(const SerializedData &data) override;

protected:
  /**
   * @brief Returns how many received bytes can be read with readByte().
   *
   * Returns the bytes left in the staging buffer if there are any. Otherwise
   * asks the OS how many bytes are waiting and reads up to one frame's worth
   * into the staging buffer without blocking.
   *
   * @return Number of bytes available; 0 if none or on a read error.
   */
  uint16_t bytesAvailable() override;

  /**
   * @brief Returns the next byte from the staging buffer.
   *
   * Only call this after bytesAvailable() has returned a non-zero count.
   *
   * @return The next received byte.
   */
  uint8_t readByte() override { return stagingBuffer[stagingHead++]; }
};
#endif
