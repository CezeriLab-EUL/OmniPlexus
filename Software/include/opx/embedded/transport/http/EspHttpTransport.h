//
// Created by dunamis on 23/04/2026.
//

/**
 * @file
 * @brief Declares EspHttpTransport, the ESP32 HTTP transport, and the path
 *        it sends frames to.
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
 * @brief The path EspHttpTransport serves (server role) and POSTs frames to
 *        (client role).
 *
 * @warning Its value is "/opx]", with a trailing ']', so it doesn't match the
 *          "/opx" path of PcHttpTransport: a PC and an ESP32 can't exchange
 *          frames over HTTP until the two agree.
 */
static constexpr const char *HTTP_ENDPOINT = "/opx]";

// httpServerTask() is declared here but never defined or used.
/// @cond
class EspHttpTransport;
static void httpServerTask(void *param);
/// @endcond

/**
 * @brief Exchanges frames between this ESP32 and one device or program over
 *        HTTP, as either the server or the client.
 *
 * Start WiFi first; the transport doesn't start it or wait for it. You
 * don't normally create the transport yourself: OpxDevice::beginHttpServer()
 * or OpxDevice::beginHttpClient() creates and registers it.
 *
 * Each frame travels as the body of an HTTP POST request to the path
 * HTTP_ENDPOINT, one frame per request, over plain HTTP. A body can be at
 * most ProtocolConstants::MAX_FRAME_SIZE bytes.
 *
 * Server role: runs a WebServer on the given port. Requests are only
 * handled inside accumulate(), which handles them for 20 milliseconds on
 * every call. OpxDevice::beginHttpServer() starts OmniPlexus's listen task, a
 * FreeRTOS task on core 0, which calls it, so most of that task's time is
 * spent here, and the other transports it polls are polled less often. A
 * POST is answered with status code 200 when its body is stored as a frame.
 * It is answered with 400 if it has no Content-Length header, is empty, or
 * is larger than MAX_FRAME_SIZE. In this role the transport only receives:
 * send() always returns false.
 *
 * Differences from PcHttpTransport's server: there is no 413 or 503 status.
 * A POST that arrives while an earlier frame is still waiting replaces it,
 * and both get 200. OmniPlexus reads each frame right after accumulate(), so
 * this only happens when two POSTs arrive within the same 20 milliseconds;
 * the earlier frame is then lost.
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
        HTTP_ENDPOINT, HTTP_POST, [this]() { handlePostRequest(); },
        [this]() {
          // called as raw bytes arrive
          HTTPRaw &raw = server->raw();
          if (raw.status == RAW_START) {
            FrameSlot::Lock lock(slot.mutex);
            if (lock.taken)
              slot.size = 0;
          } else if (raw.status == RAW_WRITE) {
            FrameSlot::Lock lock(slot.mutex);
            if (lock.taken && (slot.size + raw.currentSize) <=
                                  ProtocolConstants::MAX_FRAME_SIZE) {
              memcpy(slot.buffer + slot.size, raw.buf, raw.currentSize);
              slot.size += raw.currentSize;
            }
          } else if (raw.status == RAW_END) {
            FrameSlot::Lock lock(slot.mutex);
            if (lock.taken && slot.size > 0) {
              slot.ready = true;
            }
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
  ~EspHttpTransport() {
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

  /**
   * @brief POSTs a frame to the server (client role only).
   *
   * Blocks until the server answers, using the ESP32 HTTPClient's timeouts:
   * on the 2.0 cores, up to 5 seconds to connect and 5 seconds for the
   * answer. A non-empty answer body is stored as a received frame. It is
   * dropped, without a log message, if it is larger than
   * ProtocolConstants::MAX_FRAME_SIZE or an earlier frame is still waiting
   * to be released.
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
                   HTTP_ENDPOINT;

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
      if (payloadSize > 0 && static_cast<size_t>(payloadSize) <=
                                 ProtocolConstants::MAX_FRAME_SIZE) {
        WiFiClient *stream = http.getStreamPtr();
        if (stream) {
          FrameSlot::Lock lock(slot.mutex);
          if (lock.taken && !slot.ready) {
            const size_t bytesRead = stream->readBytes(
                slot.buffer, static_cast<size_t>(payloadSize));
            if (bytesRead > 0) {
              slot.size = bytesRead;
              slot.ready = true;
            }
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
  void handlePostRequest() {
    String contentLengthStr = server->header("Content-Length");
    if (contentLengthStr.length() != 0) {
      int expectedSize = contentLengthStr.toInt();
      if (slot.size == 0 || slot.size != expectedSize) {
        LOG(LogLevel::OP_WARNING,
            "HTTP SERVER: received POST with unexpected size");
        server->sendHeader("Connection", "close");
        server->sendHeader("Content-Length", "0");
        server->send(400);
        return;
      }
      server->sendHeader("Connection", "close");
      server->sendHeader("Content-Length", "0");
      server->send(200);
    } else {
      LOG(LogLevel::OP_WARNING,
          "HTTP SERVER: received POST without Content-Length");
      server->sendHeader("Connection", "close");
      server->sendHeader("Content-Length", "0");
      server->send(400);
    }
  }
};

#endif
