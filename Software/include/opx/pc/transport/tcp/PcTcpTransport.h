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
 * @brief Exchanges data between this PC program and one device or program
 *        over TCP, as either the server or the client.
 *
 * Call accumulate() regularly: received data is read there, and in client
 * role it is also where reconnect attempts happen.
 *
 * Server role: listens on a port on every IPv4 interface and accepts
 * connections in the background, one peer at a time. A new peer replaces the
 * current one, and any data half-received from the old peer is dropped.
 *
 * Client role: connects a socket to a host name or IP address and port. If
 * the first connection fails or the connection drops, it tries to reconnect
 * from accumulate(), at least reconnectDelayMs apart. After
 * maxReconnectAttempts failed attempts it gives up and stays disconnected.
 * After a drop it also makes one extra attempt straight away.
 *
 * isConnected() reports whether a peer is connected. To be told when the
 * peer disconnects, register a function with onClientDisconnected().
 *
 * @keywords socket, IP address, hostname, reconnect, disconnect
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

  // The Boost.Asio socket, threads and connection state live in Impl
  // (defined in PcTcpTransport.cpp), so this header does not include Boost
  // or <windows.h>.
  struct Impl;
  std::unique_ptr<Impl> impl;

public:
  /**
   * @brief Creates a server that listens on all IPv4 interfaces.
   *
   * Starts a background thread that accepts incoming connections. It checks
   * for a new connection about every 20 ms.
   *
   * @param port TCP port to listen on.
   * @throws boost::system::system_error if the port cannot be bound or set
   *         up for listening.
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
   * @brief Closes the connection and, in server role, stops listening.
   *
   * In server role it waits for the accept thread to stop, which takes up
   * to about 20 ms.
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
   * @return Number of bytes available; 0 if none or on a read error.
   *
   * @internal
   * Returns the bytes left in the staging buffer if there are any. Otherwise
   * reads whatever the socket has waiting, up to one frame's worth, into the
   * staging buffer.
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

#endif // OPX_TARGET_EMBEDDED
