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
 * @brief HTTP transport for PC hosts, in either server or client role.
 *
 * Each frame travels as the body of an HTTP POST to /opx.
 *
 * Server role: runs an HTTP server on a background thread. Each POST body
 * is stored as one received frame. If the previous frame has not been
 * released yet, the new one is rejected with status 503.
 *
 * Client role: send() POSTs the frame to the server and stores any response
 * body as a received frame.
 *
 * The httplib server, client and frame slot live in a private Impl struct,
 * so this header does not include httplib or <windows.h>.
 */
class PcHttpTransport : public ITransport {
public:
  /**
   * @brief Creates a server listening on all interfaces.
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
   * No connection is made until the first send().
   *
   * @param host Host name or IP address of the server.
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
   * @brief POSTs a serialized frame to the server (client role only).
   *
   * Blocks until the server responds or a timeout expires. A non-empty
   * response body is stored as a received frame, unless an earlier frame is
   * still waiting to be released.
   *
   * @param data The frame to send.
   * @return true if the server answered with status 200; false on a network
   *         error, another status, or when called in server role.
   */
  bool send(const SerializedData &data) override;

  /**
   * @brief Does nothing. HTTP delivers whole frames, so there is no byte
   *        stream to read.
   */
  void accumulate() override;

  /**
   * @brief Returns whether a received frame is waiting to be read.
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
  struct Impl;
  std::unique_ptr<Impl> impl;
};
#endif
