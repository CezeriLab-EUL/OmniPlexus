//
// Created by dunamis on 29/04/2026.
//

#pragma once

/**
 * @brief Reports whether a transport currently has a live connection to its
 *        peer.
 *
 * Implemented by transports whose connection can be made and lost
 * (disconnected), such as PcTcpTransport and EspTcpTransport. Transports
 * without a connection state, such as serial, don't implement it, and
 * OmniPlexus treats them as always connected.
 *
 * OpxSession uses it to check that a TCP client really connected and to
 * report whether a transport is online or offline. OpxDevice uses it to send
 * heartbeats only while at least one peer is connected.
 *
 * @keywords online, offline, disconnected, heartbeat
 */
class IConnectable {
public:
  /// Virtual, so an implementation can be deleted through an IConnectable
  /// pointer.
  virtual ~IConnectable() = default;

  /**
   * @brief Returns whether a peer is connected right now.
   *
   * Implementations must return quickly without blocking, because it can be
   * checked on every pass of the main loop. On a PC host, it may be called
   * from a different thread than the one that updates the connection, so
   * the state it reads must be safe to read from any thread.
   *
   * @return true if a peer is connected; false otherwise.
   */
  virtual bool isConnected() const = 0;
};
