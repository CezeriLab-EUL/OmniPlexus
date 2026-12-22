//
// Created by dunamis on 23/04/2026.
//

#include "opx/shared/core/Config.h" // IWYU pragma: keep

#ifndef OPX_TARGET_EMBEDDED

#include "opx/pc/transport/http/PcHttpTransport.h"

#include "external/httplib/httplib.h"
#include "opx/shared/utils/Logger.h"
#include <atomic>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

// Backstop: NOMINMAX is set in CMake, but if windows.h was pulled in without
// it, the min / max macros would break any std::min / std::max use.
#ifdef _WIN32
#undef min
#undef max
#endif

// Only used inside this file. The ESP32 transport has its own HttpRole in
// include/opx/embedded/transport/http/types.h; the two are never compiled
// together.
enum class HttpRole : uint8_t { CLIENT, SERVER };

struct PcHttpTransport::Impl {
  struct FrameSlot {
    uint8_t buffer[ProtocolConstants::MAX_FRAME_SIZE];
    size_t size = 0;
    bool ready = false;
    mutable std::mutex mtx;
  };

  HttpRole role;
  FrameSlot slot;

  // SERVER-only members
  httplib::Server svr;
  std::thread serverThread;
  std::atomic<bool> serverRunning{false};
  uint16_t listenPort = 0;

  // CLIENT-only members
  std::unique_ptr<httplib::Client> cli;

  explicit Impl(HttpRole role) : role(role) {}

  // Registers the POST handler, starts the server thread and waits until the
  // server is listening. Both lambdas capture this Impl, not the outer
  // PcHttpTransport. Throws std::runtime_error if the port can't be bound.
  void startServer() {
    svr.Post(ProtocolConstants::HTTP_ENDPOINT, [this](
                                                   const httplib::Request &req,
                                                   httplib::Response &res) {
      if (req.body.empty()) {
        res.status = 400;
        return;
      }

      const size_t incoming = req.body.size();
      if (incoming > ProtocolConstants::MAX_FRAME_SIZE) {
        LOG(LogLevel::OP_WARNING,
            "HTTP SERVER: incoming frame too large, dropping");
        res.status = 413;
        return;
      }

      {
        std::lock_guard<std::mutex> lock(slot.mtx);
        if (slot.ready) { // previous frame has not been consumed yet
          LOG(LogLevel::OP_WARNING,
              "HTTP SERVER: previous frame not consumed, dropping new frame");
          res.status = 503;
          return;
        }

        memcpy(slot.buffer, req.body.data(), incoming);
        slot.size = incoming;
        slot.ready = true;
      }

      res.status = 200;
    });

    serverRunning = true;
    serverThread = std::thread([this]() {
      svr.listen("0.0.0.0", listenPort);
      serverRunning = false;
    });

    // Returns once the server is listening, or once binding the port failed
    // (listen() then returns and the thread ends). Waiting here also means
    // the destructor's svr.stop() can't run before listen() has started,
    // which used to leave the server running and the join hanging.
    svr.wait_until_ready();
    if (!svr.is_running()) {
      serverThread.join();
      throw std::runtime_error("HTTP SERVER: could not listen on port " +
                               std::to_string(listenPort));
    }
  }
};

// server runs on a background thread so main loop can remain free
PcHttpTransport::PcHttpTransport(uint16_t port)
    : impl(std::make_unique<Impl>(HttpRole::SERVER)) {
  impl->listenPort = port;
  impl->startServer();
}

PcHttpTransport::PcHttpTransport(const char *host, uint16_t port)
    : impl(std::make_unique<Impl>(HttpRole::CLIENT)) {
  impl->cli = std::make_unique<httplib::Client>(host, port);
  impl->cli->set_connection_timeout(2); // 2 seconds
  impl->cli->set_read_timeout(10, 0);   // 10 seconds
  impl->cli->set_write_timeout(2);      // 2 seconds
  impl->cli->set_keep_alive(false);
}

PcHttpTransport::~PcHttpTransport() {
  if (impl->role == HttpRole::SERVER) {
    impl->svr.stop();
    if (impl->serverThread.joinable()) {
      impl->serverThread.join();
    }
  } else if (impl->role == HttpRole::CLIENT) {
    impl->cli.reset();
  }
}

bool PcHttpTransport::send(const SerializedData &data) {
  if (impl->role == HttpRole::CLIENT) {
    if (!impl->cli) {
      LOG(LogLevel::OP_ERROR, "HTTP CLIENT: client not initialized");
      return false;
    }

    auto res = impl->cli->Post(ProtocolConstants::HTTP_ENDPOINT,
                               reinterpret_cast<const char *>(data.data),
                               data.size, "application/octet-stream");
    if (!res) {
      LOG(LogLevel::OP_ERROR, httplib::to_string(res.error()).c_str());
      LOG(LogLevel::OP_ERROR,
          "HTTP CLIENT: request failed (no response/timeout)");
      return false;
    }
    if (res->status != 200) {
      LOG(LogLevel::OP_ERROR, ("HTTP CLIENT: server responded with status " +
                               std::to_string(res->status))
                                  .c_str());
      return false;
    }
    if (!res->body.empty()) {
      const size_t bodySize = res->body.size();
      if (bodySize > ProtocolConstants::MAX_FRAME_SIZE) {
        LOG(LogLevel::OP_WARNING,
            "HTTP CLIENT: response frame too large, ignoring body");
        return true; // We consider this a success since the request itself
                     // succeeded
      }
      std::lock_guard<std::mutex> lock(impl->slot.mtx);
      if (!impl->slot.ready) {
        memcpy(impl->slot.buffer, res->body.data(), bodySize);
        impl->slot.size = bodySize;
        impl->slot.ready = true;
      }
    }
    return true;
  }

  LOG(LogLevel::OP_WARNING,
      "HTTP SERVER: send() called but transport is in SERVER mode, ignoring");
  return false;
}

void PcHttpTransport::accumulate() {
  // intentionally empty because http doesn't operate by streaming bytes
}

bool PcHttpTransport::hasCompleteFrame() const {
  std::lock_guard<std::mutex> lock(impl->slot.mtx);
  return impl->slot.ready;
}

RawData PcHttpTransport::getFrame() {
  RawData result;
  result.data = impl->slot.buffer;
  result.size = impl->slot.size;
  return result;
}

void PcHttpTransport::releaseFrame() {
  std::lock_guard<std::mutex> lock(impl->slot.mtx);
  impl->slot.ready = false;
  impl->slot.size = 0;
}

#endif
