//
// Created by dunamis on 29/04/2026.
//

/**
 * @file
 * @brief Declares EspTcpTransport, the ESP32 TCP transport, and TcpRole.
 *
 * TcpRole is defined only if the macro TCP_ROLE_DEFINED isn't defined yet,
 * and this header then defines it, so another header can provide the same
 * enum without a clash.
 */

#pragma once

#include "opx/shared/core/Config.h" // IWYU pragma: keep

#if OPX_TARGET_ESP32
#include "opx/shared/interfaces/IConnectable.h"
#include "opx/shared/mutex/FreeRtosMutex.h"
#include "opx/shared/transport/AbstractTransport.h"
#include "opx/shared/utils/Logger.h"
#include <Arduino.h>
#include <WiFi.h>

#ifndef TCP_ROLE_DEFINED
#define TCP_ROLE_DEFINED
/// @brief Whether an EspTcpTransport is the TCP client or the server.
enum class TcpRole : uint8_t {
  CLIENT, ///< Connects to a server.
  SERVER  ///< Listens for a client to connect.
};
#endif

/**
 * @brief Exchanges data between this ESP32 and one device or program over
 *        TCP, as either the server or the client.
 *
 * Start WiFi first, by connecting to a network or starting an access point;
 * the transport doesn't start it or wait for it. You don't normally create
 * the transport yourself: OpxDevice::beginTcpServer() or
 * OpxDevice::beginTcpClient() creates and registers it, and starts
 * OmniPlexus's listen task, a FreeRTOS task on core 0 that calls
 * accumulate() for every transport. Frames you send from `loop()` are sent
 * on core 1.
 *
 * Server role: listens on a port on every interface and accepts one peer
 * at a time. While a peer is connected, a new one isn't accepted until the
 * current one disconnects. (PcTcpTransport does the opposite: a new peer
 * replaces the current one.)
 *
 * Client role: connects to a host name or IP address and port, as
 * PcTcpTransport does. If the first connection fails or the connection
 * drops, accumulate() retries at least reconnectDelayMs apart. After
 * maxReconnectAttempts failed attempts it gives up and stays disconnected
 * until you create the transport again. After a drop it also makes one
 * extra attempt straight away. Each attempt blocks the listen task while
 * it connects, for up to about 3 seconds.
 *
 * In both roles, a frame half-received when the connection drops is
 * discarded, so it can't spoil the first frame of the next connection.
 *
 * isConnected() reports whether a peer is connected. To be told when the
 * peer disconnects, register a function with onClientDisconnected().
 *
 * send() and isConnected() can be called from `loop()` while the listen
 * task runs accumulate(): the connection is guarded by the transport's own
 * lock.
 *
 * @keywords WiFi, socket, IP address, hostname, reconnect
 */
class EspTcpTransport : public AbstractTransport, public IConnectable {
public:
  /// Called when the peer disconnects. `context` is the pointer passed to
  /// onClientDisconnected().
  using DisconnectCallback = void (*)(void *context);

private:
  TcpRole role;
  WiFiServer *server = nullptr;
  WiFiClient client;
  bool clientConnected = false;
  const char *targetHost = nullptr;
  uint16_t targetPort = 0;

  uint8_t maxReconnectAttempts;
  uint32_t reconnectDelayMs;
  uint8_t reconnectAttempts = 0;
  uint32_t lastReconnectAttemptMs = 0;
  bool giveUp = false;

  DisconnectCallback disconnectCb = nullptr;
  void *disconnectCbContext = nullptr;

  // Guards `client` and `clientConnected`: accumulate() changes them on the
  // listen task while send() uses them from loop(). Rules, so it can't
  // deadlock:
  // - never held while connecting (connect a local WiFiClient, then lock
  //   only to swap it in) or while calling the disconnect callback, since
  //   FreeRtosMutex isn't recursive and the callback may send;
  // - always taken last: the listen and send locks may already be held,
  //   but nothing else is locked or logged while it is held, so the order
  //   stays listen -> send -> transport.
  mutable FreeRtosMutex connectionMutex;

  // Bytes read from `client` under connectionMutex by accumulate(), then
  // framed by AbstractTransport without the lock. Listen task only.
  uint8_t stagingBuffer[ProtocolConstants::MAX_FRAME_SIZE];
  uint16_t stagingHead = 0;
  uint16_t stagingTail = 0;

  // Holds connectionMutex for the guard's lifetime.
  /// @cond
  struct Guard {
    FreeRtosMutex &mutex;
    explicit Guard(FreeRtosMutex &m) : mutex(m) { mutex.lock(); }
    ~Guard() { mutex.unlock(); }
    Guard(const Guard &) = delete;
    Guard &operator=(const Guard &) = delete;
  };
  /// @endcond

  // Closes the old connection, connects a new WiFiClient without holding the
  // lock (it can block for seconds), then swaps it in under the lock.
  bool connectClient() {
    {
      Guard guard(connectionMutex);
      client = WiFiClient(); // reset the client object
    }
    WiFiClient fresh;
    if (!fresh.connect(targetHost, targetPort)) {
      return false;
    }
    Guard guard(connectionMutex);
    client = fresh;
    clientConnected = true;
    return true;
  }

  void handleDisconnect() {
    {
      Guard guard(connectionMutex);
      // Drop any half-received frame before a new connection can deliver
      // bytes. Every new connection (server accept, client reconnect) needs
      // clientConnected to be false, and only this function clears it, so
      // each one happens after this call.
      discardPartialFrame();
      // Bytes still staged came from the old connection too.
      stagingHead = 0;
      stagingTail = 0;
      clientConnected = false;
    }
    LOG(LogLevel::OP_WARNING, "TCP transport: Client disconnected");
    // Called without the lock: the callback may send.
    if (disconnectCb) {
      disconnectCb(disconnectCbContext);
    }
    if (role == TcpRole::CLIENT) {
      LOG(LogLevel::OP_INFO, "TCP transport: attempting reconnect...");
      if (connectClient()) {
        LOG(LogLevel::OP_INFO, "TCP transport: reconnected successfully");
      } else {
        LOG(LogLevel::OP_WARNING,
            "TCP transport: reconnect failed, will retry next accumulate()");
      }
    }
  }

public:
  /**
   * @brief Creates a server that listens on the given port.
   *
   * Start WiFi before creating it. Starting the server reports no errors.
   *
   * @param port TCP port to listen on.
   */
  explicit EspTcpTransport(uint16_t port) : role(TcpRole::SERVER) {
    server = new WiFiServer(port);
    server->begin();
    LOG(LogLevel::OP_INFO,
        "TCP transport: server started and listening for connections");
  }

  /**
   * @brief Creates a client and tries to connect straight away.
   *
   * Blocks while it connects, for up to about 3 seconds. If the attempt
   * fails, the transport is still created with an error in the log;
   * isConnected() returns false and accumulate() keeps retrying.
   *
   * @param host Host name or IP address of the server. Only the pointer is
   *             kept, so the string must stay valid for as long as the
   *             transport exists; a string literal is safest.
   * @param port TCP port of the server.
   * @param maxReconnectAttempts Reconnect attempts allowed before giving up.
   * @param reconnectDelayMs Minimum time between reconnect attempts, in
   *                         milliseconds.
   */
  EspTcpTransport(const char *host, uint16_t port,
                   uint8_t maxReconnectAttempts = 5,
                   uint32_t reconnectDelayMs = 2000)
      : role(TcpRole::CLIENT), targetHost(host), targetPort(port),
        maxReconnectAttempts(maxReconnectAttempts),
        reconnectDelayMs(reconnectDelayMs) {
    if (client.connect(targetHost, targetPort)) {
      clientConnected = true;
      reconnectAttempts = 0;
      LOG(LogLevel::OP_INFO, "TCP transport: connected to the server");
    } else {
      LOG(LogLevel::OP_ERROR,
          "TCP transport: failed to connect to the server. Will retry");
    }
  }

  /**
   * @brief Closes the connection and, in server role, stops listening.
   */
  ~EspTcpTransport() override {
    if (client) {
      client.stop();
    }
    if (server) {
      server->stop();
      delete server;
      server = nullptr;
    }
  }

  EspTcpTransport(const EspTcpTransport &) = delete;
  EspTcpTransport &operator=(const EspTcpTransport &) = delete;
  EspTcpTransport(EspTcpTransport &&) = delete;
  EspTcpTransport &operator=(EspTcpTransport &&) = delete;

  /**
   * @brief Sets the function called when the peer disconnects.
   *
   * It is called from accumulate(), so normally on the listen task (core 0),
   * before any reconnect attempt.
   *
   * @param cb Function to call, or nullptr to clear it.
   * @param context Pointer passed back to `cb` unchanged.
   */
  void onClientDisconnected(DisconnectCallback cb, void *context = nullptr) {
    disconnectCb = cb;
    disconnectCbContext = context;
  }

  /**
   * @brief Returns whether a peer is currently connected.
   *
   * @return true if a peer is connected; false otherwise.
   */
  bool isConnected() const override {
    Guard guard(connectionMutex);
    return clientConnected;
  }

  /**
   * @brief Writes a frame to the connected peer.
   *
   * @param data The frame to send.
   * @return true if every byte was written; false, with a message in the
   *         log, if no peer is connected or the write fell short.
   */
  bool send(const SerializedData &data) override {
    bool connected = false;
    size_t bytesWritten = 0;
    {
      Guard guard(connectionMutex);
      connected = clientConnected;
      if (connected) {
        bytesWritten = client.write(data.data, data.size);
      }
    }

    if (!connected) {
      LOG(LogLevel::OP_WARNING,
          "TCP transport: no client connected, cannot send data");
      return false;
    }

    if (bytesWritten != data.size) {
      LOG(LogLevel::OP_ERROR, "TCP transport: failed to send all data");
      return false;
    }

    return true;
  }

  /**
   * @brief Checks the connection and reads any received bytes into frames.
   *
   * OmniPlexus calls it regularly, from the listen task or from
   * OpxDevice::update(). In server role it accepts a waiting peer; in client
   * role, while disconnected, it makes a reconnect attempt once
   * reconnectDelayMs has passed. It also detects a closed connection and
   * calls the disconnect callback.
   */
  void accumulate() override {
    if (role == TcpRole::SERVER && !isConnected()) {
      WiFiClient incoming = server->available();
      if (incoming) {
        {
          Guard guard(connectionMutex);
          client = incoming;
          clientConnected = true;
        }
        LOG(LogLevel::OP_INFO, "TCP transport: client connected");
      }
      return;
    }

    if (role == TcpRole::CLIENT && !isConnected()) {
      if (giveUp)
        return;

      const uint32_t now = millis();
      if (now - lastReconnectAttemptMs < reconnectDelayMs)
        return;

      lastReconnectAttemptMs = now;
      reconnectAttempts++;

      LOG(LogLevel::OP_WARNING,
          "TCP transport: attempting reconnect to the server...");

      if (reconnectAttempts > maxReconnectAttempts) {
        giveUp = true;
        LOG(LogLevel::OP_ERROR,
            "TCP transport: failed to reconnect, giving up");
        return;
      }

      if (connectClient()) {
        reconnectAttempts = 0; // reset on successful reconnect
        giveUp = false;
        LOG(LogLevel::OP_INFO, "TCP transport: reconnected successfully");
      } else {
        LOG(LogLevel::OP_WARNING, "TCP transport: reconnect attempt failed");
      }

      return;
    }

    // Read what has arrived into the staging buffer under the lock; the
    // bytes are then framed without it.
    bool disconnected = false;
    {
      Guard guard(connectionMutex);
      if (!client.connected()) {
        disconnected = true;
      } else if (stagingHead >= stagingTail) {
        stagingHead = 0;
        stagingTail = 0;
        const int available = client.available();
        if (available > 0) {
          const size_t toRead =
              (static_cast<size_t>(available) < sizeof(stagingBuffer))
                  ? static_cast<size_t>(available)
                  : sizeof(stagingBuffer);
          const int bytesRead = client.read(stagingBuffer, toRead);
          if (bytesRead > 0) {
            stagingTail = static_cast<uint16_t>(bytesRead);
          }
        }
      }
    }

    if (disconnected) {
      handleDisconnect();
      return;
    }

    AbstractTransport::accumulate();
  }

protected:
  /**
   * @brief Returns how many received bytes can be read with readByte().
   *
   * @return Number of bytes available; 0 if none.
   *
   * @internal
   * Returns the bytes left in the staging buffer that accumulate() filled.
   */
  uint16_t bytesAvailable() override { return stagingTail - stagingHead; }

  /**
   * @brief Returns the next received byte.
   *
   * Only call this after bytesAvailable() has returned a non-zero count.
   *
   * @return The next received byte.
   *
   * @internal
   * Reads from the staging buffer that accumulate() filled.
   */
  uint8_t readByte() override { return stagingBuffer[stagingHead++]; }
};

#endif
