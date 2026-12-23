//
// Created by dunamis on 30/01/2026.
//

#pragma once

#include "opx/shared/core/platform.h" // IWYU pragma: keep

/// @brief Frame-format constants, built-in command types and header helpers
///        of the OmniPlexus wire protocol.
namespace ProtocolConstants {
/// Low 5 bits of every frame's header byte.
constexpr uint8_t STX_PATTERN = 0x02;
/// Selects the low 5 bits (STX_PATTERN) of a header byte.
constexpr uint8_t STX_MASK = 0x1F;
/// Bit position of the frame type (the top 3 bits) in a header byte.
constexpr uint8_t TYPE_SHIFT = 5;
/// Size of the checksum at the end of a frame, in bytes.
constexpr uint8_t CRC_SIZE = 1;
/// Size of a value's typeAndSize byte (see ValueSource), in bytes.
constexpr uint8_t TYPE_AND_SIZE_BYTE = 1;

/// Largest frame payload (header and checksum excluded), in bytes.
constexpr uint16_t MAX_PAYLOAD_SIZE = 64;
/// Unused.
constexpr uint8_t CRC_OFFSET = 1;
/// Sent when clocking in data with nothing to transmit.
constexpr uint8_t NOP_BYTE = 0x00;

/// Bytes a frame adds around its payload: header (1) and checksum (1).
constexpr uint16_t PROTOCOL_OVERHEAD = 2;
/// Largest complete frame, in bytes.
constexpr uint16_t MAX_FRAME_SIZE = MAX_PAYLOAD_SIZE + PROTOCOL_OVERHEAD;
/// Path the HTTP transports POST frames to and serve them on, on the PC and
/// the ESP32.
constexpr const char *HTTP_ENDPOINT = "/opx";

/// Sequence number of a command that expects no acknowledgement.
constexpr uint8_t SEQ_NUM_FIRE_AND_FORGET = 0x00;
/// Lowest sequence number of a command that expects an acknowledgement.
constexpr uint8_t SEQ_NUM_MIN = 0x01;
/// Highest sequence number of a command that expects an acknowledgement.
constexpr uint8_t SEQ_NUM_MAX = 0xFF;

/// Fixed bytes at the start of a response payload (none: a response has a
/// fixed size).
constexpr uint8_t RESPONSE_PREAMBLE_SIZE = 0;
/// Fixed bytes at the start of a command payload: seqNum (1), command type (2).
constexpr uint8_t COMMAND_PREAMBLE_SIZE = 3;
/// Fixed bytes at the start of a telemetry payload: source ID (2),
/// typeAndSize (1).
constexpr uint8_t TELEMETRY_PREAMBLE_SIZE = 3;
/// Fixed bytes at the start of a setting payload: setting ID (2),
/// typeAndSize (1).
constexpr uint8_t SETTING_PREAMBLE_SIZE = 3;

/// Built-in command asking a device to send all its settings.
constexpr uint16_t GET_ALL_SETTINGS_COMMAND = 0xFF00;
/// Built-in command asking devices to announce themselves.
constexpr uint16_t DISCOVER_COMMAND = 0xFD00;
/// Built-in command a device sends to announce its typeShift.
constexpr uint16_t ANNOUNCE_COMMAND = 0xFD01;
/// Built-in command sent periodically to check that a peer is alive.
constexpr uint16_t HEARTBEAT_COMMAND = 0xFC00;
/// Built-in reply to HEARTBEAT_COMMAND, carrying the replier's typeShift.
constexpr uint16_t HEARTBEAT_ACK = 0xFC01;

/// Size CommandPacker::packedSize() returns for a command with a string
/// parameter.
constexpr uint8_t STRING_SENTINEL = 0xFF;
// returned by the command packer for commands that have string params (don't
// forget to update the generator if this value is modified)

/// "No transport given": OmniPlexus picks one (the transport the last frame
/// came from, else the first active one).
static constexpr uint8_t TRANSPORT_ID_DEFAULT = 0xFF;

/// "No transport", for example for a device that isn't connected. No
/// transport can be registered with it, so a send to it fails.
static constexpr uint8_t TRANSPORT_ID_NONE = 0xFE;

/// @brief Kinds of frame, stored in the top 3 bits of the header byte.
enum class FrameType : uint8_t {
  COMMAND = 0x00,   ///< A command for a device to run.
  RESPONSE = 0x01,  ///< A device's reply to a command.
  TELEMETRY = 0x02, ///< A value a device reports, such as a sensor reading.
  SETTING = 0x03,   ///< The value of one of a device's settings.
};

/// @brief Result of a command, as reported in a CommandResponse.
///
/// Every value except TIMEOUT is sent by the device that ran the command.
enum class ResponseStatus : uint8_t {
  OK = 0x00,                   ///< The command was run.
  UNKNOWN_COMMAND_TYPE = 0X01, ///< The device doesn't know this command type.
  INVALID_PARAMS = 0X02,       ///< The command's parameters were invalid.
  HARDWARE_BUSY = 0X03,        ///< The hardware was busy; not run.
  HARDWARE_FAULT = 0X04,       ///< The hardware reported a fault.
  NOT_SUPPORTED = 0X05,        ///< Known command, but not supported.
  /// No response arrived within `ACK_TIMEOUT_MS` (Config.h). Never sent or
  /// received: CommunicationManager reports it locally, and drops any
  /// received response that carries this value.
  TIMEOUT = 0xFF,
};

/// @brief Builds the header byte of a frame of the given type.
/// @param type The frame type.
/// @return The header byte.
constexpr uint8_t encodeHeader(FrameType type) {
  return (static_cast<uint8_t>(type) << TYPE_SHIFT) | STX_PATTERN;
}

/// @brief Returns the frame type in a header byte; check it with
///        isValidFrameType() first.
/// @param header The frame's header byte.
/// @return The frame type.
constexpr FrameType decodeType(const uint8_t header) {
  return static_cast<FrameType>(header >> TYPE_SHIFT);
}

/// @brief Returns whether a byte has the start-of-frame pattern of a header.
/// @param header The byte to check.
/// @return true if its low 5 bits equal STX_PATTERN.
constexpr bool isValidHeader(const uint8_t header) {
  return (header & STX_MASK) == STX_PATTERN;
}

/// @brief Returns whether a header byte holds a known frame type.
/// @param header The frame's header byte.
/// @return true if it decodes to one of the FrameType values.
constexpr bool isValidFrameType(const uint8_t header) {
  return (header >> TYPE_SHIFT) <= static_cast<uint8_t>(FrameType::SETTING);
}

/// @brief Returns whether a command type is one of the built-in commands.
/// @param cmdType The command type.
/// @return true for GET_ALL_SETTINGS_COMMAND, DISCOVER_COMMAND,
///         ANNOUNCE_COMMAND, HEARTBEAT_COMMAND and HEARTBEAT_ACK.
constexpr bool isProtocolLevelCommand(uint16_t cmdType) {
  return cmdType == GET_ALL_SETTINGS_COMMAND || cmdType == DISCOVER_COMMAND ||
         cmdType == ANNOUNCE_COMMAND || cmdType == HEARTBEAT_COMMAND ||
         cmdType == HEARTBEAT_ACK;
}
} // namespace ProtocolConstants
