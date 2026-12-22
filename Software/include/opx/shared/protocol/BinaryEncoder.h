//
// Created by dunamis on 28/01/2026.
//

#pragma once

#include "autogen/shared/CommandPacker.h"
#include "opx/shared/core/Config.h" // IWYU pragma: keep
#include "opx/shared/interfaces/IEncoder.h"
#include "opx/shared/types/ProtocolTypes.h"
#include "opx/shared/types/RobotData.h"
#include "opx/shared/utils/CRC8.h"
#include "opx/shared/utils/Logger.h"

/**
 * @brief Encodes commands, responses, telemetry and settings in OmniPlexus's
 *        compact binary frame format, and decodes them.
 *
 * This is the encoder OmniPlexus uses on both sides (OpxSession on a PC,
 * OpxDevice on a microcontroller). You only need your own instance to build
 * or check frames outside them, or to implement the format elsewhere. It
 * needs no heap memory and keeps no state between calls, so one instance can
 * encode and decode at the same time.
 *
 * Each frame (one packet on the wire) is `[header][payload][CRC]`:
 * - **header** (1 byte): `(frameType << 5) | 0x02`. The top 3 bits are the
 *   ProtocolConstants::FrameType; the low 5 bits, always `0x02`
 *   (ProtocolConstants::STX_PATTERN), mark the start of a frame.
 * - **payload**: depends on the frame type, see below. At most 64 bytes
 *   (ProtocolConstants::MAX_PAYLOAD_SIZE), so a frame is at most 66 bytes.
 * - **CRC** (1 byte): CRC8::compute() over the header and the payload, that
 *   is every byte except the CRC itself.
 *
 * There is no length byte. A receiver works out where a frame ends from its
 * type and, for a command, from its command type (see AbstractTransport).
 *
 * | Frame type     | Header | Payload                                         |
 * |----------------|--------|-------------------------------------------------|
 * | COMMAND (0)    | `0x02` | seqNum (1), commandType (2), parameters         |
 * | RESPONSE (1)   | `0x22` | seqNum (1), commandType (2), status (1)         |
 * | TELEMETRY (2)  | `0x42` | sourceID (2), typeAndSize (1), value bytes      |
 * | SETTING (3)    | `0x62` | settingsID (2), typeAndSize (1), value bytes    |
 *
 * - commandType, sourceID and settingsID are little-endian.
 * - Command parameters follow in manifest order. A numeric parameter is just
 *   its bytes, with no typeAndSize byte; the receiver knows its type from the
 *   command type. A string parameter is its typeAndSize byte, its
 *   characters, and a terminating null.
 * - The value bytes of telemetry and settings are ValueSource::getDataSize()
 *   bytes: a number's bytes, or a string's characters and its null.
 * - Numbers inside parameters and values are copied in the processor's own
 *   byte order, which is little-endian on every supported platform (x86 and
 *   ARM PCs, ESP32, STM32, AVR).
 *
 * For example, telemetry source 0x0010 reporting the `uint8_t` value 42 is
 * the 6-byte frame `42 10 00 10 2A EA`: header, sourceID, typeAndSize (UINT8,
 * size field 0), the value, then the CRC.
 *
 * Every rejected frame or value is logged as an error, except where a
 * function's description says otherwise.
 *
 * @keywords byte layout, packet, little-endian, CRC-8, start of frame
 */
class BinaryEncoder : public IEncoder {
private:
  // Result of validateFrameHeader(): whether the header is valid and of the
  // expected type, and where the payload starts.
  /// @cond
  struct FrameParseResult {
    bool valid;
    size_t payloadStart;
  };
  /// @endcond

  FrameParseResult
  validateFrameHeader(const RawData &rawData,
                      const ProtocolConstants::FrameType expectedType) const {
    FrameParseResult result{false, 0};

    if (rawData.size < ProtocolConstants::PROTOCOL_OVERHEAD) {
      LOG(LogLevel::OP_ERROR, "Frame too small");
      return result;
    }

    size_t offset = 0;

    const uint8_t header = rawData.data[offset++];
    if (!ProtocolConstants::isValidHeader(header)) {
      LOG(LogLevel::OP_ERROR, "Invalid header");
      return result;
    }

    if (const ProtocolConstants::FrameType frameType =
            ProtocolConstants::decodeType(header);
        frameType != expectedType) {
      LOG(LogLevel::OP_ERROR, "Frame type mismatch");
      return result;
    }

    result.payloadStart = offset;
    result.valid = true;

    return result;
  };

  // Compares the CRC byte at crcOffset with CRC8::compute() over the bytes
  // before it (header + payload). Callers must have checked the frame is at
  // least crcOffset + 1 bytes long.
  bool verifyCRC(const RawData &rawData, size_t crcOffset) const {
    const uint8_t receivedCrc = rawData.data[crcOffset];

    const RawData crcData = {rawData.data, crcOffset};

    if (const uint8_t calculatedCRC = CRC8::compute(crcData);
        receivedCrc != calculatedCRC) {
      LOG(LogLevel::OP_ERROR, "CRC mismatch");
      return false;
    }

    return true;
  }

  static inline void writeUint16LE(uint8_t *dest, const uint16_t value) {
    dest[0] = value & 0xFF;
    dest[1] = (value >> 8) & 0xFF;
  }

  static inline uint16_t readUint16LE(const uint8_t *src) {
    return static_cast<uint16_t>(src[0]) | (static_cast<uint16_t>(src[1]) << 8);
  }

  static inline void writeUint32LE(uint8_t *dest, const uint32_t value) {
    dest[0] = value & 0xFF;
    dest[1] = (value >> 8) & 0xFF;
    dest[2] = (value >> 16) & 0xFF;
    dest[3] = (value >> 24) & 0xFF;
  }

  static inline uint32_t readUint32LE(const uint8_t *src) {
    return static_cast<uint32_t>(src[0]) |
           (static_cast<uint32_t>(src[1]) << 8) |
           (static_cast<uint32_t>(src[2]) << 16) |
           (static_cast<uint32_t>(src[3]) << 24);
  }

  // Writes header + payload + CRC into out and sets out.size. Fails, leaving
  // out untouched, if the frame would exceed MAX_FRAME_SIZE.
  bool buildFrame(const ProtocolConstants::FrameType type, const void *payload,
                  const size_t payloadSize, SerializedData &out) {
    if (payloadSize + ProtocolConstants::PROTOCOL_OVERHEAD >
        ProtocolConstants::MAX_FRAME_SIZE) {
      LOG(LogLevel::OP_ERROR, "Payload too large for frame");
      return false;
    }

    size_t offset = 0;

    out.data[offset++] = ProtocolConstants::encodeHeader(type);

    memcpy(&out.data[offset], payload, payloadSize);
    offset += payloadSize;

    RawData rawData{out.data, offset};
    out.data[offset] = CRC8::compute(rawData);

    offset += ProtocolConstants::CRC_SIZE;
    out.size = offset;

    return true;
  }

public:
  /**
   * @copydoc IEncoder::serializeCommand
   *
   * The payload is `seqNum`, then the commandType (little-endian) and the
   * parameters as the generated CommandPacker::pack() writes them (see the
   * class description). Fails if the command type is neither generated from
   * your manifest nor a built-in command.
   *
   * The parameters aren't checked against the manifest: a numeric parameter
   * is sent as the manifest type's number of bytes, whatever type the
   * ValueSource holds, so give each parameter its exact manifest type.
   */
  SerializedData serializeCommand(const Command &cmd, uint8_t seqNum) override {
    uint8_t payload[ProtocolConstants::MAX_FRAME_SIZE];
    size_t offset = 0;

    payload[offset++] = seqNum;

    size_t payloadSize = CommandPacker::pack(cmd, &payload[offset]);
    if (payloadSize == 0) {
      LOG(LogLevel::OP_ERROR, "Failed to pack command");
      return SerializedData{};
    }
    offset += payloadSize;

    if (SerializedData result; buildFrame(ProtocolConstants::FrameType::COMMAND,
                                          payload, offset, result)) {
      return result;
    }

    return SerializedData{};
  }

  /**
   * @copydoc IEncoder::deserializeCommand
   *
   * Checks the header, that the payload holds at least the sequence number,
   * and the CRC; then decodes with the generated CommandPacker::unpack(). That
   * rejects an unknown command type, a payload too short for the command's
   * parameters, and a malformed string parameter. Bytes after the last
   * parameter are ignored. The sequence number isn't returned,
   * since Command has no field for it.
   */
  bool deserializeCommand(const RawData &rawData, Command &cmdOut) override {
    auto frameInfo =
        validateFrameHeader(rawData, ProtocolConstants::FrameType::COMMAND);
    if (!frameInfo.valid) {
      return false;
    }

    const size_t payloadSize =
        rawData.size - ProtocolConstants::PROTOCOL_OVERHEAD;
    if (payloadSize < 1) {
      LOG(LogLevel::OP_ERROR, "Invalid command frame size");
      return false;
    }

    const size_t crcOffset = rawData.size - ProtocolConstants::CRC_SIZE;
    if (!verifyCRC(rawData, crcOffset)) {
      return false;
    }

    // the +1 and -1 is to skip seqNum
    if (!CommandPacker::unpack(&rawData.data[frameInfo.payloadStart + 1],
                               payloadSize - 1, cmdOut)) {
      LOG(LogLevel::OP_ERROR, "Failed to unpack command");
      return false;
    }

    return true;
  }

  /**
   * @copybrief IEncoder::extractCommandPayload
   *
   * With BinaryEncoder, `payloadOut` receives the whole packed command: the
   * commandType (2 bytes, little-endian) followed by the parameters, which is
   * everything in the payload after the sequence number. That is the input
   * CommandPacker::unpack() expects. Only the header, the CRC and the size are
   * checked here; the command type and parameters are checked when the bytes
   * are unpacked.
   *
   * @param frame One complete received frame.
   * @param payloadOut Receives the packed command.
   * @param outCapacity Size of `payloadOut` in bytes; nothing is written past
   *        it.
   * @param payloadSizeOut Receives the number of bytes written to
   *        `payloadOut`.
   * @param seqNumOut Receives the command's sequence number.
   * @return true if `frame` is a valid command frame whose packed command fits
   *         in `outCapacity` and 255 bytes; false otherwise, with nothing
   *         written to the outputs.
   */
  bool extractCommandPayload(const RawData &frame, uint8_t *payloadOut,
                             size_t outCapacity, uint8_t &payloadSizeOut,
                             uint8_t &seqNumOut) override {
    auto frameInfo =
        validateFrameHeader(frame, ProtocolConstants::FrameType::COMMAND);
    if (!frameInfo.valid)
      return false;

    const size_t payloadSize =
        frame.size - ProtocolConstants::PROTOCOL_OVERHEAD;
    if (payloadSize < 1) {
      LOG(LogLevel::OP_ERROR, "Invalid command frame size");
      return false;
    }

    const size_t crcOffset = frame.size - ProtocolConstants::CRC_SIZE;
    if (!verifyCRC(frame, crcOffset))
      return false;

    // The packed command (commandType + params) is everything after seqNum.
    const size_t packedSize = payloadSize - 1;
    // payloadSizeOut is a uint8_t, so a size above 255 couldn't be reported.
    if (packedSize > outCapacity || packedSize > 0xFF) {
      LOG(LogLevel::OP_ERROR, "Command payload too large for buffer");
      return false;
    }

    seqNumOut = frame.data[frameInfo.payloadStart];
    payloadSizeOut = static_cast<uint8_t>(packedSize);
    memcpy(payloadOut, &frame.data[frameInfo.payloadStart + 1], packedSize);

    return true;
  }

  /**
   * @copydoc IEncoder::serializeResponse
   *
   * The payload is 4 bytes: `seqNum`, the commandType (little-endian) and the
   * status, so the frame is always 6 bytes. It never fails.
   */
  SerializedData serializeResponse(const CommandResponse &response) override {
    uint8_t payload[sizeof(CommandResponse)];
    payload[0] = response.seqNum;
    writeUint16LE(&payload[1], response.commandType);
    payload[3] = static_cast<uint8_t>(response.status);

    if (SerializedData result;
        buildFrame(ProtocolConstants::FrameType::RESPONSE, payload,
                   sizeof(CommandResponse), result)) {
      return result;
    }
    return SerializedData{};
  }

  /**
   * @copydoc IEncoder::deserializeResponse
   *
   * The payload must be exactly 4 bytes (a 6-byte frame), and the CRC must
   * match. The status byte is passed on as received; it isn't checked against
   * the ProtocolConstants::ResponseStatus values.
   */
  bool deserializeResponse(const RawData &rawData,
                           CommandResponse &responseOut) override {
    auto frameInfo =
        validateFrameHeader(rawData, ProtocolConstants::FrameType::RESPONSE);
    if (!frameInfo.valid) {
      return false;
    }

    const size_t payloadSize =
        rawData.size - ProtocolConstants::PROTOCOL_OVERHEAD;
    if (payloadSize != sizeof(CommandResponse)) {
      LOG(LogLevel::OP_ERROR, "Invalid response payload size");
      return false;
    }

    const size_t crcOffset = rawData.size - ProtocolConstants::CRC_SIZE;
    if (!verifyCRC(rawData, crcOffset)) {
      return false;
    }

    const uint8_t *p = &rawData.data[frameInfo.payloadStart];
    responseOut.seqNum = p[0];
    responseOut.commandType = readUint16LE(&p[1]);
    responseOut.status = static_cast<ProtocolConstants::ResponseStatus>(p[3]);

    return true;
  }

  /**
   * @copydoc IEncoder::serializeTelemetry
   *
   * The payload is the sourceID (little-endian), the value's typeAndSize byte
   * and its ValueSource::getDataSize() bytes; a string includes its null.
   * Fails if the value doesn't pass ValueSource::isValidWireValue(). Values
   * stored by assignment, initDefault() or clear() always pass; only a
   * typeAndSize byte or data set by hand (setTypeAndSize(),
   * setTypeAndSizeRaw(), getDataMutable()) can fail.
   */
  SerializedData serializeTelemetry(const Telemetry &telemetry) override {
    if (!ValueSource::isValidWireValue(telemetry.getTypeAndSize(),
                                       telemetry.getData())) {
      LOG(LogLevel::OP_ERROR, "Invalid telemetry value, not encoding it");
      return SerializedData{};
    }

    uint8_t payload[ProtocolConstants::MAX_PAYLOAD_SIZE];
    size_t offset = 0;

    writeUint16LE(&payload[offset], telemetry.sourceID);
    offset += 2;

    payload[offset++] = telemetry.getTypeAndSize();

    const size_t dataSize = telemetry.getDataSize();
    memcpy(&payload[offset], telemetry.getData(), dataSize);
    offset += dataSize;

    if (SerializedData result; buildFrame(
            ProtocolConstants::FrameType::TELEMETRY, payload, offset, result)) {
      return result;
    }

    return SerializedData{};
  }

  /**
   * @copydoc IEncoder::deserializeTelemetry
   *
   * Rejects a payload shorter than 3 bytes (sourceID and typeAndSize), a CRC
   * mismatch, a payload whose length isn't exactly 3 bytes plus the value's
   * size (bytes missing or left over), and a value that fails
   * ValueSource::isValidWireValue(). When it returns false, `telemetryOut` is
   * left unchanged.
   */
  bool deserializeTelemetry(const RawData &rawData,
                            Telemetry &telemetryOut) override {
    auto frameInfo =
        validateFrameHeader(rawData, ProtocolConstants::FrameType::TELEMETRY);
    if (!frameInfo.valid) {
      return false;
    }

    const size_t payloadSize =
        rawData.size - ProtocolConstants::PROTOCOL_OVERHEAD;
    if (payloadSize < 3) { // minimum: sourceID(2) + typeAndSize(1)
      LOG(LogLevel::OP_ERROR, "Invalid telemetry payload size");
      return false;
    }

    const size_t crcOffset = rawData.size - ProtocolConstants::CRC_SIZE;
    if (!verifyCRC(rawData, crcOffset)) {
      return false;
    }

    const uint8_t *p = &rawData.data[frameInfo.payloadStart];

    // Size the value from its typeAndSize byte without touching telemetryOut,
    // so a rejected frame leaves it unchanged.
    ValueSource received;
    received.setTypeAndSizeRaw(p[2]);
    const size_t dataSize = received.getDataSize();
    if (dataSize + 3 != payloadSize) {
      LOG(LogLevel::OP_ERROR, "Invalid telemetry data size");
      return false;
    }

    if (!ValueSource::isValidWireValue(p[2], &p[3])) {
      LOG(LogLevel::OP_ERROR, "Malformed telemetry value");
      return false;
    }

    telemetryOut.sourceID = readUint16LE(p);
    telemetryOut.setTypeAndSizeRaw(p[2]);
    memcpy(telemetryOut.getDataMutable(), &p[3], dataSize);

    return true;
  }

  /**
   * @copydoc IEncoder::serializeSetting
   *
   * The payload is the settingsID (little-endian), the value's typeAndSize
   * byte and its ValueSource::getDataSize() bytes; a string includes its
   * null. Fails if the value doesn't pass ValueSource::isValidWireValue().
   * Values stored by assignment, initDefault() or clear() always pass; only a
   * typeAndSize byte or data set by hand (setTypeAndSize(),
   * setTypeAndSizeRaw(), getDataMutable()) can fail.
   */
  SerializedData serializeSetting(const SettingsData &setting) override {
    if (!ValueSource::isValidWireValue(setting.getTypeAndSize(),
                                       setting.getData())) {
      LOG(LogLevel::OP_ERROR, "Invalid setting value, not encoding it");
      return SerializedData{};
    }

    uint8_t payload[ProtocolConstants::MAX_PAYLOAD_SIZE];
    size_t offset = 0;

    writeUint16LE(&payload[offset], setting.settingsID);
    offset += 2;

    payload[offset++] = setting.getTypeAndSize();

    const size_t dataSize = setting.getDataSize();
    memcpy(&payload[offset], setting.getData(), dataSize);
    offset += dataSize;

    if (SerializedData result; buildFrame(ProtocolConstants::FrameType::SETTING,
                                          payload, offset, result)) {
      return result;
    }

    return SerializedData{};
  }

  /**
   * @copydoc IEncoder::deserializeSetting
   *
   * Rejects a payload shorter than 3 bytes (settingsID and typeAndSize), a
   * CRC mismatch, a payload whose length isn't exactly 3 bytes plus the
   * value's size (bytes missing or left over), and a value that fails
   * ValueSource::isValidWireValue(). When it returns false, `settingOut` is
   * left unchanged.
   */
  bool deserializeSetting(const RawData &rawData,
                          SettingsData &settingOut) override {
    auto frameInfo =
        validateFrameHeader(rawData, ProtocolConstants::FrameType::SETTING);
    if (!frameInfo.valid) {
      return false;
    }

    const size_t payloadSize =
        rawData.size - ProtocolConstants::PROTOCOL_OVERHEAD;
    if (payloadSize < 3) {
      // minimum: settingsID(2) + typeAndSize(1)
      LOG(LogLevel::OP_ERROR, "Invalid setting payload size");
      return false;
    }

    const size_t crcOffset = rawData.size - ProtocolConstants::CRC_SIZE;
    if (!verifyCRC(rawData, crcOffset)) {
      return false;
    }

    const uint8_t *p = &rawData.data[frameInfo.payloadStart];

    // Size the value from its typeAndSize byte without touching settingOut,
    // so a rejected frame leaves it unchanged.
    ValueSource received;
    received.setTypeAndSizeRaw(p[2]);
    const size_t dataSize = received.getDataSize();
    if (dataSize + 3 != payloadSize) {
      LOG(LogLevel::OP_ERROR, "Invalid setting data size");
      return false;
    }

    if (!ValueSource::isValidWireValue(p[2], &p[3])) {
      LOG(LogLevel::OP_ERROR, "Malformed setting value");
      return false;
    }

    settingOut.settingsID = readUint16LE(p);
    settingOut.setTypeAndSizeRaw(p[2]);
    memcpy(settingOut.getDataMutable(), &p[3], dataSize);

    return true;
  }

  /**
   * @copydoc IEncoder::computeIntegrityCode
   *
   * Returns CRC8::compute() of the bytes. To check a received frame yourself,
   * compute it over every byte except the last and compare the result with
   * the last byte.
   */
  uint8_t computeIntegrityCode(const RawData &rawData) override {
    return CRC8::compute(rawData);
  }
};
