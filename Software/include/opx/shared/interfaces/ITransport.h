//
// Created by dunamis on 25/02/2026.
//

#pragma once

#include "opx/shared/types/ProtocolTypes.h"

/**
 * @brief Sends frames to, and receives frames from, one link such as a
 *        serial port, a TCP connection or HTTP.
 *
 * The built-in transports (serial, TCP, HTTP) implement it. Implement it
 * yourself to carry OmniPlexus frames over another link, such as Bluetooth
 * or a radio module, then register it on a device with
 * OpxDevice::addRawTransport(). Links that deliver a byte stream should
 * derive from AbstractTransport, which already turns incoming bytes into
 * frames.
 *
 * How OmniPlexus calls it, on each listen pass:
 * 1. accumulate(), to take in whatever has arrived.
 * 2. hasCompleteFrame(); if it returns true:
 * 3. getFrame(), to read the frame, and then
 * 4. releaseFrame(), before calling accumulate() again.
 *
 * What an implementation must provide:
 * - At most one received frame is held at a time. It stays unchanged from
 *   the moment hasCompleteFrame() returns true until releaseFrame() is
 *   called. If accumulate() is called before releaseFrame(), data received
 *   meanwhile may be dropped; AbstractTransport drops it.
 * - On hosts that send and listen on separate threads (PC hosts and ESP32),
 *   send() can run at the same time as the receive functions, and on ESP32
 *   two send() calls can overlap when a device forwards frames between
 *   transports. send() should be safe to call from several threads at once.
 *   Calls to the receive functions never overlap.
 *
 * @keywords custom transport, byte stream, Bluetooth, radio
 */
class ITransport {
public:
  /// Virtual, so an implementation can be deleted through an ITransport
  /// pointer.
  virtual ~ITransport() = default;

  /**
   * @brief Sends one complete frame to the other end.
   *
   * May block until the frame is written, or for a request/response link
   * such as HTTP, until the reply arrives.
   *
   * @param data The frame to send, as produced by an IEncoder.
   * @return true if the frame was sent; false if it wasn't, for example
   *         because there is no connection.
   */
  virtual bool send(const SerializedData &data) = 0;

  /**
   * @brief Takes in data that has arrived since the last call.
   *
   * Must return quickly, because OmniPlexus calls it for every transport on
   * each listen pass. Links that deliver whole frames, such as HTTP, may do
   * nothing here.
   */
  virtual void accumulate() = 0;

  /**
   * @brief Returns whether a complete received frame is ready for
   *        getFrame().
   *
   * @return true if a frame is waiting to be read and released; false
   *         otherwise.
   */
  virtual bool hasCompleteFrame() const = 0;

  /**
   * @brief Returns the received frame.
   *
   * Only call it after hasCompleteFrame() has returned true. The returned
   * data points into the transport's own buffer, so it is only valid until
   * releaseFrame() is called.
   *
   * @return The frame's bytes and size.
   */
  virtual RawData getFrame() = 0;

  /**
   * @brief Marks the current frame as handled, so the transport can receive
   *        the next one.
   */
  virtual void releaseFrame() = 0;
};
