//
// Created by dunamis on 02/03/2026.
//

#pragma once

#include "opx/shared/types/ProtocolTypes.h"

/**
 * @file
 * @brief Declares CRC8::compute(), the checksum that protects every
 *        OmniPlexus frame.
 */

/**
 * @brief Computes the CRC-8 checksum OmniPlexus appends to every frame.
 *
 * Receivers use it as an integrity check, to detect and drop frames that
 * were corrupted in transit. It is the CRC-8/SMBUS variant, with polynomial
 * 0x07; compute() lists its full parameters.
 *
 * @keywords CRC-8/SMBUS, polynomial 0x07, error detection, integrity check,
 *           corruption
 */
namespace CRC8 {
/**
 * @brief Computes the CRC-8 checksum of a sequence of bytes.
 *
 * BinaryEncoder appends this to each frame, computed over the header and
 * payload, and receivers drop a frame whose checksum doesn't match. Use it
 * to build or check frames in your own code, or to implement the protocol
 * in another language.
 *
 * Parameters, as used in CRC catalogues:
 * - polynomial `0x07` (x^8 + x^2 + x + 1)
 * - initial value `0x00`
 * - not reflected: input and output are processed most significant bit first
 * - final XOR `0x00`
 *
 * These are the parameters of CRC-8/SMBUS (often just called "CRC-8"). The
 * checksum of the ASCII string "123456789" is `0xF4`, and that of no bytes is
 * `0x00`.
 *
 * @param rawData The bytes to check: its first `size` bytes from `data`.
 * @return The checksum.
 */
inline uint8_t compute(const RawData &rawData) {
  uint8_t crc = 0x00;

  for (size_t i = 0; i < rawData.size; ++i) {
    crc ^= rawData.data[i];

    for (uint8_t bit = 0; bit < 8; ++bit) {
      if (crc & 0x80) {
        crc = (crc << 1) ^ 0x07; // polynomial x^8 + x^2 + x + 1
      } else {
        crc <<= 1;
      }
    }
  }
  return crc;
}
} // namespace CRC8
