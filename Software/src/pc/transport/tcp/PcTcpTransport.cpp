//
// Created by dunamis on 30/04/2026.
//

#include "opx/shared/core/Config.h" // IWYU pragma: keep

#ifndef OPX_TARGET_EMBEDDED

#include "opx/pc/transport/tcp/PcTcpTransport.h"

#include "opx/shared/utils/Logger.h"
#include <algorithm>
#include <atomic>
#include <boost/asio.hpp>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>

// Backstop: NOMINMAX is set in CMake, but if windows.h was pulled in without
// it, these macros would break std::min / std::max below.
#ifdef _WIN32
#undef min
#undef max
#endif

// Only used inside this file. The ESP32 transport has its own TcpRole in
// EspTcpTransport.h; the two are never compiled together.
enum class TcpRole : uint8_t { CLIENT, SERVER };

struct PcTcpTransport::Impl {
  TcpRole role;
  boost::asio::io_context ioContext;
  boost::asio::ip::tcp::socket socket{ioContext};
  std::unique_ptr<boost::asio::ip::tcp::acceptor> acceptor;

  std::thread acceptThread;
  mutable std::mutex socketMutex;
  // Set when `socket` is replaced by a new connection, so bytesAvailable()
  // can drop a frame half-received from the old one. Guarded by socketMutex.
  bool newConnection = false;

  std::atomic<bool> clientConnected{false};

  std::string targetHost;
  uint16_t targetPort = 0;
  uint8_t maxReconnectAttempts;
  uint32_t reconnectDelayMs;
  uint8_t reconnectAttempts = 0;
  bool giveUp = false;
  std::chrono::steady_clock::time_point lastReconnectAttemptTime;

  DisconnectCallback disconnectCb = nullptr;
  void *disconnectCbContext = nullptr;

  // Server role.
  Impl()
      : role(TcpRole::SERVER), maxReconnectAttempts(0), reconnectDelayMs(0) {}

  // Client role.
  Impl(const char *host, uint16_t port, uint8_t maxReconnectAttempts,
       uint32_t reconnectDelayMs)
      : role(TcpRole::CLIENT), targetHost(host), targetPort(port),
        maxReconnectAttempts(maxReconnectAttempts),
        reconnectDelayMs(reconnectDelayMs),
        lastReconnectAttemptTime(std::chrono::steady_clock::now()) {}

  void handleDisconnect() {
    clientConnected = false;
    LOG(LogLevel::OP_WARNING, "TCP transport: client disconnected");
    {
      std::lock_guard<std::mutex> lock(socketMutex);
      boost::system::error_code ec;
      socket.close(ec);
    }
    if (disconnectCb) {
      disconnectCb(disconnectCbContext);
    }
    if (role == TcpRole::CLIENT) {
      LOG(LogLevel::OP_INFO, "TCP transport: attempting reconnect...");
      if (tryConnect()) {
        LOG(LogLevel::OP_INFO, "TCP transport: reconnected successfully");
      } else {
        LOG(LogLevel::OP_WARNING,
            "TCP transport: reconnect failed, will retry next accumulate()");
      }
    }
  }

  bool tryConnect() {
    try {
      boost::asio::ip::tcp::resolver resolver(ioContext);
      auto endpoints = resolver.resolve(targetHost, std::to_string(targetPort));
      std::lock_guard<std::mutex> lock(socketMutex);
      if (socket.is_open()) {
        boost::system::error_code ec;
        socket.close(ec);
      }
      boost::asio::connect(socket, endpoints);
      newConnection = true;
      clientConnected = true;
      reconnectAttempts = 0;
      giveUp = false;
      return true;
    } catch (const std::exception &e) {
      clientConnected = false;
      return false;
    }
  }

  // The thread captures this Impl, not the outer PcTcpTransport.
  void startAcceptLoop() {
    acceptThread = std::thread([this]() {
      while (true) {
        try {
          boost::asio::ip::tcp::socket newSocket(ioContext);
          acceptor->accept(newSocket);
          {
            std::lock_guard<std::mutex> lock(socketMutex);
            if (socket.is_open()) {
              boost::system::error_code ec;
              socket.close(ec);
            }
            socket = std::move(newSocket);
            newConnection = true;
            clientConnected = true;
          }
          LOG(LogLevel::OP_INFO, "TCP SERVER: client connected");
        } catch (const std::exception &e) {
          // Acceptor was closed (destructor called) — exit cleanly
          break;
        }
      }
    });
  }
};

PcTcpTransport::PcTcpTransport(uint16_t port)
    : impl(std::make_unique<Impl>()) {
  boost::asio::ip::tcp::endpoint endpoint(boost::asio::ip::tcp::v4(), port);
  impl->acceptor = std::make_unique<boost::asio::ip::tcp::acceptor>(
      impl->ioContext, endpoint);
  LOG(LogLevel::OP_INFO, "TCP SERVER: listening for connections");
  impl->startAcceptLoop();
}

PcTcpTransport::PcTcpTransport(const char *host, uint16_t port,
                               uint8_t maxReconnectAttempts,
                               uint32_t reconnectDelayMs)
    : impl(std::make_unique<Impl>(host, port, maxReconnectAttempts,
                                  reconnectDelayMs)) {
  if (impl->tryConnect()) {
    LOG(LogLevel::OP_INFO, "TCP CLIENT: connected to server");
  } else {
    LOG(LogLevel::OP_WARNING,
        "TCP CLIENT: initial connection failed, will retry in accumulate()");
  }
}

PcTcpTransport::~PcTcpTransport() {
  impl->clientConnected = false;
  {
    std::lock_guard<std::mutex> lock(impl->socketMutex);
    if (impl->socket.is_open()) {
      boost::system::error_code ec;
      impl->socket.close(ec);
    }
  }
  if (impl->acceptor) {
    boost::system::error_code ec;
    impl->acceptor->close(ec); // causes accept() to throw, exiting the thread
    if (impl->acceptThread.joinable()) {
      impl->acceptThread.join();
    }
    impl->acceptor.reset();
  }
}

void PcTcpTransport::onClientDisconnected(DisconnectCallback cb,
                                          void *context) {
  impl->disconnectCb = cb;
  impl->disconnectCbContext = context;
}

bool PcTcpTransport::isConnected() const {
  return impl->clientConnected.load();
}

bool PcTcpTransport::send(const SerializedData &data) {
  if (!impl->clientConnected) {
    LOG(LogLevel::OP_WARNING, "TCP transport: send() called but not connected");
    return false;
  }
  try {
    std::lock_guard<std::mutex> lock(impl->socketMutex);
    const size_t bytesWritten = boost::asio::write(
        impl->socket, boost::asio::buffer(data.data, data.size));
    return bytesWritten == data.size;
  } catch (const std::exception &e) {
    LOG(LogLevel::OP_ERROR, "TCP transport: send() failed");
    return false;
  }
}

void PcTcpTransport::accumulate() {
  if (impl->role == TcpRole::SERVER && !impl->clientConnected) {
    return;
  }

  if (impl->role == TcpRole::CLIENT && !impl->clientConnected) {
    if (impl->giveUp)
      return;

    const auto now = std::chrono::steady_clock::now();
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            now - impl->lastReconnectAttemptTime)
            .count();

    if (elapsed < static_cast<long>(impl->reconnectDelayMs))
      return;

    impl->lastReconnectAttemptTime = now;
    impl->reconnectAttempts++;

    LOG(LogLevel::OP_WARNING, "TCP CLIENT: reconnect attempt...");

    if (impl->reconnectAttempts > impl->maxReconnectAttempts) {
      LOG(LogLevel::OP_ERROR,
          "TCP CLIENT: max reconnect attempts reached, giving up");
      impl->giveUp = true;
      return;
    }

    if (impl->tryConnect()) {
      LOG(LogLevel::OP_INFO, "TCP CLIENT: reconnected successfully");
    } else {
      LOG(LogLevel::OP_WARNING, "TCP CLIENT: reconnect attempt failed");
    }
    return;
  }

  bool disconnected = false;
  {
    std::lock_guard<std::mutex> lock(impl->socketMutex);
    if (!impl->socket.is_open()) {
      disconnected = true;
    } else {
      boost::system::error_code ec;
      impl->socket.non_blocking(true, ec);
      uint8_t peek;
      impl->socket.receive(boost::asio::buffer(&peek, 1),
                           boost::asio::ip::tcp::socket::message_peek, ec);
      impl->socket.non_blocking(false, ec);

      if (ec == boost::asio::error::eof ||
          ec == boost::asio::error::connection_reset) {
        disconnected = true;
      }
    }
  } // ← mutex released here before handleDisconnect()

  if (disconnected) {
    impl->handleDisconnect();
    return;
  }

  AbstractTransport::accumulate();
}

uint16_t PcTcpTransport::bytesAvailable() {
  // If staging buffer still has unread bytes, report those first
  if (stagingHead < stagingTail) {
    return stagingTail - stagingHead;
  }

  // Reset staging buffer
  stagingHead = 0;
  stagingTail = 0;

  // In server role the accept thread can replace the socket at any time, so
  // read it only under socketMutex. Never called with socketMutex already
  // held: accumulate() releases it before calling
  // AbstractTransport::accumulate().
  size_t bytesRead = 0;
  {
    std::lock_guard<std::mutex> lock(impl->socketMutex);
    if (impl->newConnection) {
      impl->newConnection = false;
      discardPartialFrame();
    }

    boost::system::error_code ec;
    const size_t available = impl->socket.available(ec);
    if (ec || available == 0)
      return 0;

    const size_t toRead = std::min(available, sizeof(stagingBuffer));

    bytesRead =
        impl->socket.read_some(boost::asio::buffer(stagingBuffer, toRead), ec);

    if (ec || bytesRead == 0)
      return 0;
  }

  stagingTail = static_cast<uint16_t>(bytesRead);
  return stagingTail;
}

#endif
