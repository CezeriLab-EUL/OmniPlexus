//
// Created by dunamis on 23/04/2026.
//

/**
 * @file
 * @brief Defines HttpRole, which says whether an ESP32 HTTP transport is the
 *        client or the server.
 */

#pragma once

#include <cstdint>

/// @brief Whether an EspHttpTransport is the HTTP client or the server.
enum class HttpRole : uint8_t {
  CLIENT, ///< Sends frames as POST requests to a server.
  SERVER  ///< Receives frames as POST requests from a client.
};
