//
// Created by dunamis on 23/04/2026.
//

#pragma once

#include "opx/shared/core/Config.h" // IWYU pragma: keep

#ifndef OPX_TARGET_EMBEDDED
#include "opx/shared/interfaces/ITransport.h"
#include "opx/shared/types/ProtocolTypes.h"
#include <cstdint>
#include <memory>

/**
 * @brief Exchanges frames between this PC program and one device or program
 *        over HTTP, as either the server or the client.
 *
 * Each frame travels as the body of an HTTP POST request to the endpoint
 * ProtocolConstants::HTTP_ENDPOINT ("/opx"), one frame per request. A body can
 * be at most ProtocolConstants::MAX_FRAME_SIZE bytes. Plain HTTP only; there is
 * no HTTPS.
 *
 * Server role: runs a web server on a background thread, listening on the
 * given port on every IPv4 interface. Each POST body is stored as one
 * received frame and answered with status code 200. A request is refused
 * with 400 if its body is empty, 413 if the body is too large, or 503 if
 * the previous frame hasn't been released yet; the sender can retry later.
 * In this role the transport only receives: send() always returns false, so
 * it can't send replies, acknowledgements or telemetry back.
 *
 * Client role: send() POSTs the frame to the server and waits for the
 * answer. A non-empty answer body is stored as a received frame, so the
 * client only receives data in answer to its own requests. Each request
 * opens a new connection.
 *
 * @keywords POST, web server, endpoint, status code, request
 */
class PcHttpTransport : public ITransport {
public:
  /**
   * @brief Creates a server that listens on all IPv4 interfaces.
   *
   * The server runs on a background thread, so the caller's loop stays free.
   * The constructor returns once the server is listening.
   *
   * @param port TCP port to listen on.
   * @throws std::runtime_error if the server cannot listen on the port (for
   *         example, it is already in use).
   */
  explicit PcHttpTransport(uint16_t port);

  /**
   * @brief Creates a client that POSTs frames to the given server.
   *
   * No connection is made until the first send(), so the constructor never
   * fails because the server is unreachable.
   *
   * @param host Host name or IP address of the server, without "http://"
   *             or a path, such as "192.168.4.1" or "robot.local".
   * @param port TCP port of the server.
   */
  PcHttpTransport(const char *host, uint16_t port);

  /**
   * @brief Stops the server and joins its thread (server role), or frees
   *        the HTTP client (client role).
   */
  ~PcHttpTransport() override;

  PcHttpTransport(const PcHttpTransport &) = delete;
  PcHttpTransport &operator=(const PcHttpTransport &) = delete;
  PcHttpTransport(PcHttpTransport &&) = delete;
  PcHttpTransport &operator=(PcHttpTransport &&) = delete;

  /**
   * @brief POSTs a frame to the server (client role only).
   *
   * Blocks until the server answers: up to 2 seconds to connect, 2 to send
   * the request and 10 for the answer. A non-empty answer body is stored
   * as a received frame. It is dropped if an earlier frame is still waiting
   * to be released, or, with a warning in the log, if it is larger than
   * ProtocolConstants::MAX_FRAME_SIZE.
   *
   * @param data The frame to send.
   * @return true if the server answered with status 200; false on a network
   *         error or timeout, another status, or when called in server role.
   */
  bool send(const SerializedData &data) override;

  /**
   * @brief Does nothing. HTTP delivers whole frames, so there is no byte
   *        stream to read.
   */
  void accumulate() override;

  /**
   * @brief Returns whether a received frame is waiting to be read.
   *
   * @return true from the moment a frame is stored until releaseFrame() is
   *         called.
   */
  bool hasCompleteFrame() const override;

  /**
   * @brief Returns the waiting frame without copying it.
   *
   * The data points into this transport's internal buffer. It stays valid
   * until releaseFrame() is called. Only call this after
   * hasCompleteFrame() has returned true.
   *
   * @return The frame's data pointer and size.
   */
  RawData getFrame() override;

  /**
   * @brief Marks the waiting frame as consumed, so the next one can be
   *        stored.
   */
  void releaseFrame() override;

private:
  // The httplib server, client and frame slot live in Impl (defined in
  // PcHttpTransport.cpp), so this header does not include httplib or
  // <windows.h>.
  struct Impl;
  std::unique_ptr<Impl> impl;
};
#endif
