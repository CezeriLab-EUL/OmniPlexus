//
// Created by dunamis on 25/02/2026.
//

#pragma once

#include "autogen/shared/CommandPacker.h"
#include "opx/shared/core/ValueSource.h"
#include "opx/shared/interfaces/ITransport.h"
#include "opx/shared/utils/CRC8.h"

/**
 * @brief Turns a stream of received bytes into frames, so a byte-stream
 *        transport only has to move bytes.
 *
 * Derive from it to carry OmniPlexus frames over a link that delivers bytes
 * with no message boundaries, such as a UART, a USB serial port or a TCP
 * socket. PcSerialTransport, PcTcpTransport, ArduinoSerialTransport and
 * EspTcpTransport are built this way.
 *
 * **What a subclass implements:**
 * - send(): write one complete frame to the link.
 * - bytesAvailable(): how many received bytes can be read now.
 * - readByte(): return the next received byte.
 *
 * AbstractTransport implements the rest of ITransport: accumulate() reads the
 * available bytes and assembles them into a frame, and hasCompleteFrame(),
 * getFrame() and releaseFrame() hand that frame to OmniPlexus. A subclass can
 * override accumulate() to do its own work first, such as checking the
 * connection, and then call AbstractTransport::accumulate().
 *
 * **How frames are found.** Frames carry no length byte. The accumulator
 * waits for a valid header byte, which gives the frame type, and works out
 * the frame's length from the type and the bytes that follow:
 * - A response has a fixed size.
 * - Telemetry and settings: from the value's typeAndSize byte.
 * - A command: from the command type and the packed size the code generator
 *   computed for it. A command with a string parameter is measured from the
 *   string's typeAndSize byte.
 *
 * The last byte of every frame is a CRC-8 checksum, which is checked before
 * the frame is handed over. Because command sizes come from the generated
 * code, both ends must be built from the same manifests: a command type the
 * receiver doesn't know is treated as having no parameters, so if it has
 * any, its frame fails the checksum and is dropped.
 *
 * **Bad input.** Bytes that can't start a frame are skipped, with a warning
 * in the log. A frame is dropped, with an error in the log, if it is longer
 * than ProtocolConstants::MAX_FRAME_SIZE bytes, if it is a string command
 * whose string position is invalid, or if its checksum doesn't match. The
 * accumulator then resets and looks for the next header byte. The dropped
 * bytes aren't scanned again, and a data byte that looks like a header can
 * start a false frame, so after corrupted data the next frame may be lost
 * too.
 *
 * **One frame at a time.** Once a frame is complete, no other frame is
 * assembled until releaseFrame() is called, and the bytes that follow wait
 * in the link. OmniPlexus releases each frame before calling accumulate()
 * again; if accumulate() is called before then, it reads one byte and
 * discards it.
 *
 * @keywords framing, resync, CRC, UART, custom transport
 */
class AbstractTransport : public ITransport {
private:
  enum class AccumulatorState : uint8_t {
    WAITING_FOR_HEADER,
    READING_PREAMBLE,
    READING_STRING_TYPESIZE,
    READING_REMAINDER,
    VALIDATING_CRC,
    FRAME_READY
  };

  uint8_t accumulateBuffer[ProtocolConstants::MAX_FRAME_SIZE];
  uint8_t readyBuffer[ProtocolConstants::MAX_FRAME_SIZE];
  bool frameConsumed = true;
  uint8_t bytesCollected = 0;
  AccumulatorState state = AccumulatorState::WAITING_FOR_HEADER;

  ProtocolConstants::FrameType currentFrameType =
      ProtocolConstants::FrameType::COMMAND;
  uint8_t preambleTarget = 0;
  uint8_t remainderTarget = 0;
  uint8_t stringBytesUntilTypeAndSize = 0;

protected:
  /**
   * @brief Returns how many received bytes readByte() can return now.
   *
   * Implemented by the subclass. accumulate() calls it before every
   * readByte(), so it must be quick and must never block. It may report
   * fewer bytes than have arrived, for example only those already copied
   * into a buffer; accumulate() keeps calling it until it returns 0.
   *
   * @return The number of bytes ready to read; 0 if none, or if the link is
   *         closed or failed.
   */
  virtual uint16_t bytesAvailable() = 0;

  /**
   * @brief Returns the next received byte.
   *
   * Implemented by the subclass. Only called right after bytesAvailable()
   * has returned a non-zero count.
   *
   * @return The next byte, in the order received.
   */
  virtual uint8_t readByte() = 0;

  /**
   * @brief Drops a frame that has only partly arrived.
   *
   * Call it when the next bytes can't belong to the frame in progress, for
   * example after reconnecting or when a new peer replaces the old one.
   * Otherwise the old frame's first bytes are joined to the new data, and
   * that frame and possibly the next are lost to a checksum error. A
   * complete frame waiting for releaseFrame() is never dropped.
   *
   * @internal
   * A complete frame waiting to be consumed (FRAME_READY) is kept:
   * resetting it would leave frameConsumed false and block every later
   * frame.
   */
  void discardPartialFrame() {
    if (state != AccumulatorState::FRAME_READY) reset();
  }

public:
  /**
   * @brief Writes one complete frame to the link.
   *
   * Implemented by the subclass. See ITransport::send() for when it is
   * called and how it may run alongside the receive functions.
   *
   * @param data The frame to send.
   * @return true if the whole frame was written; false otherwise.
   */
  bool send(const SerializedData &data) override = 0;

  /**
   * @brief Reads the bytes that have arrived and assembles them into a
   *        frame.
   *
   * Reads until no bytes are available or a frame is complete, so it
   * returns quickly and never waits for data. If a frame is already waiting
   * for releaseFrame(), it reads one byte and discards it.
   */
  void accumulate() override {
    while (bytesAvailable() > 0) {
      const uint8_t byte = readByte();
      processByte(byte);

      if (state == AccumulatorState::FRAME_READY) {
        break;
      }
    }
  }

  /**
   * @brief Returns whether a complete frame is waiting.
   *
   * @return true from the moment a frame passes its checksum until
   *         releaseFrame() is called.
   */
  bool hasCompleteFrame() const override {
    return state == AccumulatorState::FRAME_READY;
  }

  /**
   * @brief Returns the waiting frame.
   *
   * Only call it after hasCompleteFrame() has returned true. The data points
   * into this transport and stays valid until releaseFrame() is called.
   *
   * @return The whole frame, from its header byte to its checksum byte.
   */
  RawData getFrame() override {
    RawData result;
    result.data = readyBuffer;
    result.size = bytesCollected;
    return result;
  }

  /**
   * @brief Marks the waiting frame as handled, so the next frame can be
   *        received on the next accumulate().
   */
  void releaseFrame() override {
    frameConsumed = true;
    reset();
  }

private:
  uint8_t computeRemainingPayload() {
    if (currentFrameType == ProtocolConstants::FrameType::RESPONSE) {
      return sizeof(CommandResponse);
    }

    if (currentFrameType == ProtocolConstants::FrameType::TELEMETRY) {
      // Buffer layout: [0]=header, [1..2]=sourceID, [3]=typeAndSize
      ValueSource temp;
      temp.setTypeAndSizeRaw(accumulateBuffer[3]);
      return static_cast<uint8_t>(temp.getDataSize());
    }

    if (currentFrameType == ProtocolConstants::FrameType::SETTING) {
      // Buffer layout: [0]=header, [1..2]=settingID, [3]=typeAndSize
      ValueSource temp;
      temp.setTypeAndSizeRaw(accumulateBuffer[3]);
      return static_cast<uint8_t>(temp.getDataSize());
    }

    if (currentFrameType == ProtocolConstants::FrameType::COMMAND) {
      // Buffer layout: [0]=header, [1]=seqNum, [2..3]=commandType
      // (little-endian)
      const uint16_t commandType =
          static_cast<uint16_t>(accumulateBuffer[2]) |
          (static_cast<uint16_t>(accumulateBuffer[3]) << 8);
      const uint8_t size = CommandPacker::packedSize(commandType);

      if (size == ProtocolConstants::STRING_SENTINEL) {
        return ProtocolConstants::STRING_SENTINEL;
      }

      // pack() output includes commandType(2) at front; preamble already read
      // it. remainder = everything pack() writes after the commandType prefix.
      return (size >= 2) ? (size - 2) : 0;
    }

    return 0;
  }

  void processByte(const uint8_t byte) {
    if (bytesCollected >= ProtocolConstants::MAX_FRAME_SIZE) {
      LOG(LogLevel::OP_ERROR, "Frame buffer overflow, resetting");
      reset();
      return;
    }

    switch (state) {
    case AccumulatorState::WAITING_FOR_HEADER: {
      if (!ProtocolConstants::isValidHeader(byte) ||
          !ProtocolConstants::isValidFrameType(byte)) {
        LOG(LogLevel::OP_WARNING, "Discarding invalid header byte");
        break;
      }
      bytesCollected = 0;
      accumulateBuffer[bytesCollected++] = byte;
      currentFrameType = ProtocolConstants::decodeType(byte);

      if (currentFrameType == ProtocolConstants::FrameType::RESPONSE) {
        remainderTarget = computeRemainingPayload();
        state = AccumulatorState::READING_REMAINDER;
      } else {
        if (currentFrameType == ProtocolConstants::FrameType::COMMAND) {
          preambleTarget = ProtocolConstants::COMMAND_PREAMBLE_SIZE;
        } else if (currentFrameType ==
                       ProtocolConstants::FrameType::TELEMETRY ||
                   currentFrameType == ProtocolConstants::FrameType::SETTING) {
          preambleTarget =
              ProtocolConstants::SETTING_PREAMBLE_SIZE; // both are 3
        }
        state = AccumulatorState::READING_PREAMBLE;
      }
      break;
    }

    case AccumulatorState::READING_PREAMBLE: {
      accumulateBuffer[bytesCollected++] = byte;
      if (bytesCollected == 1 + preambleTarget) {
        const uint8_t remaining = computeRemainingPayload();

        if (remaining == ProtocolConstants::STRING_SENTINEL) {
          const uint16_t commandType =
              static_cast<uint16_t>(accumulateBuffer[2]) |
              (static_cast<uint16_t>(accumulateBuffer[3]) << 8);
          // How many bytes from start-of-payload until typeAndSize?
          // We've already collected preambleTarget bytes after header.
          // stringParamOffset is from start-of-payload (index 1).
          // Bytes already collected after header = preambleTarget (=
          // COMMAND_PREAMBLE_SIZE = 3).
          const uint8_t offset = CommandPacker::stringParamOffset(commandType);
          // The typeAndSize byte can't be inside the preamble already read;
          // a lower offset (e.g. 0 for no case) would wrap the subtraction.
          if (offset < preambleTarget) {
            LOG(LogLevel::OP_ERROR, "Invalid string param offset, resetting");
            reset();
            break;
          }
          stringBytesUntilTypeAndSize = offset - preambleTarget;
          state = AccumulatorState::READING_STRING_TYPESIZE;
        } else if (remaining == 0) {
          state = AccumulatorState::VALIDATING_CRC;
        } else {
          remainderTarget = remaining;
          state = AccumulatorState::READING_REMAINDER;
        }
      }
      break;
    }

    case AccumulatorState::READING_STRING_TYPESIZE: {
      accumulateBuffer[bytesCollected++] = byte;

      if (stringBytesUntilTypeAndSize > 0) {
        stringBytesUntilTypeAndSize--;
        break;
      }

      ValueSource temp;
      temp.setTypeAndSizeRaw(byte);
      const uint8_t strDataSize = static_cast<uint8_t>(temp.getDataSize());
      remainderTarget = strDataSize;

      if (remainderTarget == 0) {
        state = AccumulatorState::VALIDATING_CRC;
      } else {
        state = AccumulatorState::READING_REMAINDER;
      }

      break;
    }

    case AccumulatorState::READING_REMAINDER: {
      accumulateBuffer[bytesCollected++] = byte;
      remainderTarget--;

      if (remainderTarget == 0) {
        state = AccumulatorState::VALIDATING_CRC;
      }

      break;
    }

    case AccumulatorState::VALIDATING_CRC: {
      const uint8_t receivedCRC = byte;
      accumulateBuffer[bytesCollected++] = byte;
      RawData toCheck{accumulateBuffer,
                      static_cast<size_t>(bytesCollected - 1)};
      const uint8_t calculatedCRC = CRC8::compute(toCheck);
      if (receivedCRC != calculatedCRC) {
        LOG(LogLevel::OP_ERROR, "CRC mismatch, resetting");
        reset();
      } else {
        if (!frameConsumed) {
          LOG(LogLevel::OP_WARNING,
              "Previous frame not released, dropping new frame");
          reset();
        } else {
          memcpy(readyBuffer, accumulateBuffer, bytesCollected);
          frameConsumed = false;
          state = AccumulatorState::FRAME_READY;
        }
      }

      break;
    }

    case AccumulatorState::FRAME_READY: {
      break;
    }
    }
  }

  void reset() {
    bytesCollected = 0;
    preambleTarget = 0;
    remainderTarget = 0;
    stringBytesUntilTypeAndSize = 0;
    currentFrameType = ProtocolConstants::FrameType::COMMAND;
    state = AccumulatorState::WAITING_FOR_HEADER;
  }
};
