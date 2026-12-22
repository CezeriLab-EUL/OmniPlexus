//
// Created by dunamis on 23/04/2026.
//

/**
 * @file
 * @brief Declares EspHttpTransport, the ESP32 HTTP transport.
 */

#pragma once

#include "opx/shared/core/Config.h" // IWYU pragma: keep

#if OPX_TARGET_ESP32
#include "opx/shared/constants/ProtocolConstants.h"
#include "opx/shared/interfaces/ITransport.h"
#include "opx/shared/types/ProtocolTypes.h"
#include "opx/shared/utils/Logger.h"
#include "types.h"
#include <Arduino.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <WiFi.h>

/**
 * @brief Exchanges frames between this ESP32 and one device or program over
 *        HTTP, as either the server or the client.
 *
 * Start WiFi first; the transport doesn't start it or wait for it. You
 * don't normally create the transport yourself: OpxDevice::beginHttpServer()
 * or OpxDevice::beginHttpClient() creates and registers it.
 *
 * Each frame travels as the body of an HTTP POST request to the path
 * ProtocolConstants::HTTP_ENDPOINT, the same as PcHttpTransport, one frame
 * per request, over plain HTTP. A body can be at most
 * ProtocolConstants::MAX_FRAME_SIZE bytes.
 *
 * Server role: runs a WebServer on the given port. Requests are only
 * handled inside accumulate(), which handles them for 20 milliseconds on
 * every call. OpxDevice::beginHttpServer() starts OmniPlexus's listen task, a
 * FreeRTOS task on core 0, which calls it, so most of that task's time is
 * spent here, and the other transports it polls are polled less often. A
 * POST is answered with status code 200 when its body is stored as a frame.
 * Otherwise nothing is stored, and it is answered with 400 if the body is
 * empty, there is no valid Content-Length header, or the body doesn't match
 * it; with 413 if the body is larger than MAX_FRAME_SIZE; or with 503 if the
 * previous frame hasn't been released yet, so the sender can retry later.
 * In this role the transport only receives: send() always returns false.
 *
 * This matches PcHttpTransport's server, except that a Content-Length header
 * is required, so a chunked request is refused with 400.
 *
 * Client role: send() POSTs the frame to the server and waits for the
 * answer. A non-empty answer body is stored as a received frame, so the
 * client only receives data in answer to its own requests. Each request
 * opens a new connection. OpxDevice::beginHttpClient() doesn't start the
 * listen task, so unless another transport has started it, received frames
 * are picked up by OpxDevice::update().
 *
 * @keywords POST, WebServer, HTTPClient, endpoint, status code
 */
class EspHttpTransport : public ITransport {
  // One received frame, shared between the WebServer's request handlers and
  // the receive functions under a FreeRTOS mutex.
  /// @cond
  struct FrameSlot {
    uint8_t buffer[ProtocolConstants::MAX_FRAME_SIZE];
    size_t size = 0;
    bool ready = false;
    SemaphoreHandle_t mutex = nullptr;

    void init() { mutex = xSemaphoreCreateMutex(); }

    struct Lock {
      const SemaphoreHandle_t &handle;
      bool taken;
      explicit Lock(const SemaphoreHandle_t &h) : handle(h), taken(false) {
        taken = (xSemaphoreTake(handle, portMAX_DELAY) == pdTRUE);
      }
      ~Lock() {
        if (taken) {
          xSemaphoreGive(handle);
        }
      }
    };
  };
  /// @endcond

  HttpRole role;
  FrameSlot slot;

  // Server role: the body of the POST being received. The upload handler
  // only writes here; handlePostRequest() checks the request and only then
  // copies the body into the slot. Both run inside server->handleClient(),
  // on the task calling accumulate(), so these need no lock.
  uint8_t incoming[ProtocolConstants::MAX_FRAME_SIZE];
  size_t incomingSize = 0; // bytes received, including any that didn't fit
  bool incomingOverflowed = false; // the body didn't fit in `incoming`

  WebServer *server = nullptr;
  uint16_t listenPort = 0;

  uint16_t targetPort = 0;
  String targetHost;

public:
  /**
   * @brief Creates a server that listens on the given port.
   *
   * Start WiFi before creating it. Starting the server reports no errors.
   * Requests are only handled while accumulate() runs.
   *
   * @param port TCP port to listen on.
   */
  explicit EspHttpTransport(uint16_t port)
      : role(HttpRole::SERVER), listenPort(port) {
    slot.init();

    server = new WebServer(listenPort);

    server->on(
        ProtocolConstants::HTTP_ENDPOINT, HTTP_POST,
        [this]() { handlePostRequest(); },
        [this]() {
          // Called as the body arrives. Only collects it into `incoming`;
          // the slot isn't touched until handlePostRequest() accepts it.
          HTTPRaw &raw = server->raw();
          if (raw.status == RAW_START || raw.status == RAW_ABORTED) {
            incomingSize = 0;
            incomingOverflowed = false;
          } else if (raw.status == RAW_WRITE) {
            if (!incomingOverflowed &&
                raw.currentSize <=
                    ProtocolConstants::MAX_FRAME_SIZE - incomingSize) {
              memcpy(incoming + incomingSize, raw.buf, raw.currentSize);
            } else {
              incomingOverflowed = true;
            }
            incomingSize += raw.currentSize;
          }
        });

    const char *headerKeys[] = {"Content-Length"};
    size_t headerKeysCount = sizeof(headerKeys) / sizeof(char *);
    server->collectHeaders(headerKeys, headerKeysCount);
    server->begin();
  }

  /**
   * @brief Creates a client that POSTs frames to the given server.
   *
   * No connection is made until the first send(), so the constructor never
   * fails because the server is unreachable.
   *
   * @param host Host name or IP address of the server, without "http://"
   *             or a path, such as "192.168.4.1". It is copied.
   * @param port TCP port of the server.
   */
  EspHttpTransport(const char *host, uint16_t port)
      : role(HttpRole::CLIENT), targetHost(host), targetPort(port) {
    slot.init();
  }

  /**
   * @brief Stops the server (server role) and frees the transport's
   *        resources.
   */
  ~EspHttpTransport() override {
    if (role == HttpRole::SERVER) {
      if (server) {
        server->stop();
        delete server;
        server = nullptr;
      }
    }

    if (slot.mutex) {
      vSemaphoreDelete(slot.mutex);
      slot.mutex = nullptr;
    }
  }

  EspHttpTransport(const EspHttpTransport &) = delete;
  EspHttpTransport &operator=(const EspHttpTransport &) = delete;
  EspHttpTransport(EspHttpTransport &&) = delete;
  EspHttpTransport &operator=(EspHttpTransport &&) = delete;

  /**
   * @brief POSTs a frame to the server (client role only).
   *
   * Blocks until the server answers, using the ESP32 HTTPClient's timeouts:
   * on the 2.0 cores, up to 5 seconds to connect and 5 seconds for the
   * answer. A non-empty answer body is stored as a received frame. It is
   * dropped, with a warning in the log, if it is larger than
   * ProtocolConstants::MAX_FRAME_SIZE, its size isn't given in a
   * Content-Length header, or an earlier frame is still waiting to be
   * released.
   *
   * @param data The frame to send.
   * @return true if the server answered with status 200; false, with a
   *         message in the log, on a network error or timeout, another
   *         status, or when called in server role.
   */
  bool send(const SerializedData &data) override {
    if (role == HttpRole::CLIENT) {
      HTTPClient http;

      // Build the full URL: http://host:port/opx
      String url = String("http://") + targetHost + ":" + String(targetPort) +
                   ProtocolConstants::HTTP_ENDPOINT;

      http.begin(url);
      http.addHeader("Content-Type", "application/octet-stream");
      const int httpCode = http.POST(const_cast<uint8_t *>(data.data),
                                     static_cast<int>(data.size));

      if (httpCode <= 0) {
        LOG(LogLevel::OP_ERROR, "HTTP CLIENT: POST failed");
        http.end();
        return false;
      }

      if (httpCode != HTTP_CODE_OK) {
        LOG(LogLevel::OP_WARNING,
            "HTTP CLIENT: server returned non-200 status");
        http.end();
        return false;
      }

      // If the server sent data back, store it as an incoming frame.
      const int payloadSize = http.getSize();
      if (payloadSize < 0) {
        LOG(LogLevel::OP_WARNING,
            "HTTP CLIENT: answer body has no Content-Length, ignoring it");
      } else if (static_cast<size_t>(payloadSize) >
                 ProtocolConstants::MAX_FRAME_SIZE) {
        LOG(LogLevel::OP_WARNING,
            "HTTP CLIENT: answer body too large, ignoring it");
      } else if (payloadSize > 0) {
        WiFiClient *stream = http.getStreamPtr();
        if (stream) {
          bool slotBusy = false;
          {
            FrameSlot::Lock lock(slot.mutex);
            if (lock.taken && !slot.ready) {
              const size_t bytesRead = stream->readBytes(
                  slot.buffer, static_cast<size_t>(payloadSize));
              if (bytesRead > 0) {
                slot.size = bytesRead;
                slot.ready = true;
              }
            } else {
              slotBusy = true;
            }
          }
          if (slotBusy) {
            LOG(LogLevel::OP_WARNING, "HTTP CLIENT: previous frame not "
                                      "consumed, ignoring answer body");
          }
        }
      }

      http.end();
      return true;
    }

    LOG(LogLevel::OP_WARNING,
        "HTTP SERVER: send() not supported in server role");
    return false;
  }

  /**
   * @brief Handles incoming requests for 20 milliseconds (server role).
   *
   * Blocks for the whole 20 milliseconds even if nothing arrives. In client
   * role it does nothing, because frames arrive in the answers to send().
   */
  void accumulate() override {
    if (server) {
      const unsigned long start = millis();
      while (millis() - start < 20) { // pump for 20ms
        server->handleClient();
      }
    }
  }

  /**
   * @brief Returns whether a received frame is waiting to be read.
   *
   * @return true from the moment a frame is stored until releaseFrame() is
   *         called.
   */
  bool hasCompleteFrame() const override {
    FrameSlot::Lock lock(slot.mutex);
    return lock.taken && slot.ready;
  }

  /**
   * @brief Returns the waiting frame without copying it.
   *
   * The data points into this transport's internal buffer. It stays valid
   * until releaseFrame() is called. Only call this after hasCompleteFrame()
   * has returned true.
   *
   * @return The frame's data pointer and size.
   */
  RawData getFrame() override {
    RawData result;
    result.data = slot.buffer;
    result.size = slot.size;
    return result;
  }

  /**
   * @brief Marks the waiting frame as consumed, so the next one can be
   *        stored.
   */
  void releaseFrame() override {
    FrameSlot::Lock lock(slot.mutex);
    if (lock.taken) {
      slot.ready = false;
      slot.size = 0;
    }
  }

private:
  // Parses a Content-Length header value. Returns false unless it is a
  // positive decimal number that fits in a size_t.
  static bool parseContentLength(const String &text, size_t &out) {
    if (text.length() == 0) {
      return false;
    }
    size_t value = 0;
    for (unsigned int i = 0; i < text.length(); i++) {
      const char c = text[i];
      if (c < '0' || c > '9') {
        return false;
      }
      const size_t digit = static_cast<size_t>(c - '0');
      if (value > (SIZE_MAX - digit) / 10) {
        return false;
      }
      value = value * 10 + digit;
    }
    if (value == 0) {
      return false;
    }
    out = value;
    return true;
  }

  // Runs once the whole body has been collected into `incoming`. Checks it
  // in the same order as PcHttpTransport and only then stores it as a frame.
  void handlePostRequest() {
    int status = 200;
    size_t contentLength = 0;

    if (incomingSize == 0) {
      LOG(LogLevel::OP_WARNING, "HTTP SERVER: received POST with empty body");
      status = 400;
    } else if (!parseContentLength(server->header("Content-Length"),
                                   contentLength)) {
      LOG(LogLevel::OP_WARNING,
          "HTTP SERVER: received POST without a valid Content-Length");
      status = 400;
    } else if (contentLength != incomingSize) {
      LOG(LogLevel::OP_WARNING,
          "HTTP SERVER: received POST with unexpected size");
      status = 400;
    } else if (incomingOverflowed) {
      LOG(LogLevel::OP_WARNING,
          "HTTP SERVER: incoming frame too large, dropping");
      status = 413;
    } else {
      bool stored = false;
      {
        FrameSlot::Lock lock(slot.mutex);
        if (lock.taken && !slot.ready) {
          memcpy(slot.buffer, incoming, incomingSize);
          slot.size = incomingSize;
          slot.ready = true;
          stored = true;
        }
      }
      if (!stored) {
        LOG(LogLevel::OP_WARNING,
            "HTTP SERVER: previous frame not consumed, dropping new frame");
        status = 503;
      }
    }

    incomingSize = 0;
    incomingOverflowed = false;

    server->sendHeader("Connection", "close");
    server->sendHeader("Content-Length", "0");
    server->send(status);
  }
};

#endif
