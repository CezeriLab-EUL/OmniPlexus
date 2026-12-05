//
// Created by dunamis on 30/04/2026.
//

#pragma once

#include "opx/shared/core/Config.h" // IWYU pragma: keep

#ifndef OPX_TARGET_EMBEDDED
#include "opx/shared/interfaces/IConnectable.h"
#include "opx/shared/transport/AbstractTransport.h"
#include <cstdint>
#include <memory>

/**
 * @brief Raw TCP transport for PC hosts, in either server or client role.
 *
 * Server role: listens on a port and accepts one peer at a time on a
 * background thread. A newly accepted peer replaces the current one.
 *
 * Client role: connects to a host and port, and reconnects from
 * accumulate() after a disconnect, up to a set number of attempts.
 *
 * The Boost.Asio socket, threads and connection state live in a private
 * Impl struct, so this header does not include Boost or <windows.h>.
 */
class PcTcpTransport : public AbstractTransport, public IConnectable {
public:
  /// Called when the peer disconnects. `context` is the pointer passed to
  /// onClientDisconnected().
  using DisconnectCallback = void (*)(void *context);

private:
  uint8_t stagingBuffer[ProtocolConstants::MAX_FRAME_SIZE];
  uint16_t stagingHead = 0;
  uint16_t stagingTail = 0;

  struct Impl;
  std::unique_ptr<Impl> impl;

public:
  /**
   * @brief Creates a server that listens on all IPv4 interfaces.
   *
   * Starts a background thread that accepts incoming connections.
   *
   * @param port TCP port to listen on.
   * @throws boost::system::system_error if the port cannot be bound.
   */
  explicit PcTcpTransport(uint16_t port);

  /**
   * @brief Creates a client and tries to connect straight away.
   *
   * If the first attempt fails, the transport is still created;
   * isConnected() returns false and accumulate() keeps retrying.
   *
   * @param host Host name or IP address of the server.
   * @param port TCP port of the server.
   * @param maxReconnectAttempts Reconnect attempts allowed before giving up.
   * @param reconnectDelayMs Minimum time between reconnect attempts, in
   *                         milliseconds.
   */
  PcTcpTransport(const char *host, uint16_t port,
                 uint8_t maxReconnectAttempts = 5,
                 uint32_t reconnectDelayMs = 2000);

  /**
   * @brief Closes the socket and, in server role, stops the accept thread.
   */
  ~PcTcpTransport() override;

  PcTcpTransport(const PcTcpTransport &) = delete;
  PcTcpTransport &operator=(const PcTcpTransport &) = delete;
  PcTcpTransport(PcTcpTransport &&) = delete;
  PcTcpTransport &operator=(PcTcpTransport &&) = delete;

  /**
   * @brief Sets the function called when the peer disconnects.
   *
   * @param cb Function to call, or nullptr to clear it.
   * @param context Pointer passed back to `cb` unchanged.
   */
  void onClientDisconnected(DisconnectCallback cb, void *context = nullptr);

  /**
   * @brief Returns whether a peer is currently connected.
   */
  bool isConnected() const override;

  /**
   * @brief Writes a serialized frame to the connected peer, blocking until
   *        done.
   *
   * @param data The frame to send.
   * @return true if every byte was written; false if not connected or the
   *         write failed.
   */
  bool send(const SerializedData &data) override;

  /**
   * @brief Checks the connection and reads any received bytes into frames.
   *
   * Call this regularly. In client role, while disconnected, it makes a
   * reconnect attempt once reconnectDelayMs has passed. It also detects a
   * closed connection and calls the disconnect callback.
   */
  void accumulate() override;

protected:
  /**
   * @brief Returns how many received bytes can be read with readByte().
   *
   * Returns the bytes left in the staging buffer if there are any. Otherwise
   * reads whatever the socket has waiting, up to one frame's worth, into the
   * staging buffer.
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

#endif // OPX_TARGET_EMBEDDED
