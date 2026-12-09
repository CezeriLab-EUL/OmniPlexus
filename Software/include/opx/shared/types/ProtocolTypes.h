//
// Created by dunamis on 29/01/2026.
//

#pragma once

#include "opx/shared/constants/ProtocolConstants.h"
#include "opx/shared/core/ValueSource.h"

/**
 * @brief Refers to the bytes of a received frame without copying them.
 *
 * Transports hand incoming frames to encoders in this form
 * (ITransport::getFrame(), then IEncoder::deserializeCommand() and the other
 * deserialize functions). It doesn't own the bytes: they stay in the
 * transport's receive buffer, so they are only valid until the transport
 * releases the frame (ITransport::releaseFrame()). Copy them to keep them
 * longer.
 *
 * @keywords incoming frame, buffer view, non-owning, lifetime
 */
struct RawData {
  uint8_t *data; ///< The frame's first byte (its header).
  size_t size;   ///< Length of the frame in bytes, checksum included.
};

/**
 * @brief Holds one complete encoded frame, ready to send.
 *
 * The IEncoder serialize functions fill it and ITransport::send() sends it.
 * Its buffer has a fixed size (ProtocolConstants::MAX_FRAME_SIZE), so it
 * needs no heap memory. A size of 0 means encoding failed and there is
 * nothing to send.
 *
 * @keywords outgoing frame, send buffer, wire bytes, fixed-size
 */
struct SerializedData {
  /// The frame's bytes; only the first size bytes are used.
  uint8_t data[ProtocolConstants::MAX_FRAME_SIZE];
  size_t size = 0; ///< Number of bytes used in data; 0 if encoding failed.
};

#pragma pack(push, 1)

/**
 * @brief Describes a command to send to a device, or one received from it.
 *
 * commandType is the command's ID: a constant generated from a device
 * manifest (such as `ExampleDeviceCommandType::PING`) or one of the built-in
 * commands in ProtocolConstants. params holds up to three parameter values, in
 * the order the manifest lists them; parameters the command doesn't have are
 * left empty. Read a parameter by converting it to its exact manifest type, for
 * example `static_cast<uint8_t>(cmd.params[0])`; see ValueSource for what
 * happens if the type doesn't match.
 *
 * The struct is packed (53 bytes) so it has the same layout on every
 * platform.
 *
 * @keywords request, parameters, manifest, command ID
 */
struct Command {
  uint16_t commandType; ///< Which command this is (its ID).
  /// Parameter values in manifest order; unused ones are empty.
  ValueSource params[3];
};

/**
 * @brief Reports whether a device ran a command.
 *
 * A device sends one back for a command it received, with sendResponse()
 * (for example OpxDevice::sendResponse()), typically when the sender asked
 * for an acknowledgement. seqNum and commandType identify the command it
 * answers; status gives the result. When it arrives, OmniPlexus marks that
 * command as acknowledged and passes the response to the receiver's response
 * callback.
 *
 * @keywords acknowledgement, ACK, reply, result
 */
struct CommandResponse {
  uint8_t seqNum;       ///< Sequence number of the command it answers.
  uint16_t commandType; ///< ID of the command it answers.
  ProtocolConstants::ResponseStatus status; ///< How the command went.
};

#pragma pack(pop)

static_assert(sizeof(Command) == 53, "Command must be exactly 53 bytes");
static_assert(sizeof(CommandResponse) == 4,
              "CommandResponse must be exactly 4 bytes");
