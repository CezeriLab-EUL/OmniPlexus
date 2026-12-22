//
// Created by dunamis on 29/01/2026.
//

#pragma once

#include "opx/shared/types/ProtocolTypes.h"
#include "opx/shared/types/RobotData.h"

/**
 * @brief Converts commands, responses, telemetry and settings to and from
 *        the bytes sent over a transport.
 *
 * OmniPlexus uses BinaryEncoder, its compact binary wire format. Implement
 * this interface only to use a different wire format, and hand it to
 * CommunicationManager.
 *
 * Every serialize function returns one complete frame (one packet on the
 * wire), ready for ITransport::send(). It returns a frame with size 0 if the value can't be
 * encoded; callers treat that as an error. Every deserialize function takes
 * one complete received frame and returns false if the frame is not of the
 * expected kind, is too short, fails the integrity check (with BinaryEncoder,
 * a CRC-8 checksum), or holds a malformed value (see
 * ValueSource::isValidWireValue()). The output argument is only valid when it
 * returns true.
 *
 * Threading: OmniPlexus encodes outgoing frames and decodes incoming ones
 * under separate locks, so on a multi-threaded host one thread can be
 * serializing while another is deserializing. Implementations should keep no
 * changing state between calls.
 *
 * @keywords serialize, deserialize, wire format, packet, checksum
 */
class IEncoder {
public:
  /// Virtual, so an implementation can be deleted through an IEncoder
  /// pointer.
  virtual ~IEncoder() = default;

  /**
   * @brief Encodes a command into a frame.
   *
   * @param cmd The command to send.
   * @param seqNum Sequence number the receiver copies into its response, so
   *        the response can be matched to this command. Use
   *        ProtocolConstants::SEQ_NUM_FIRE_AND_FORGET when no response is
   *        expected.
   * @return The frame, or a frame with size 0 if the command can't be
   *         encoded.
   */
  virtual SerializedData serializeCommand(const Command &cmd,
                                          uint8_t seqNum) = 0;

  /**
   * @brief Decodes a received command frame.
   *
   * @param rawData One complete received frame.
   * @param cmdOut Receives the command.
   * @return true if `rawData` is a valid command frame; false otherwise.
   */
  virtual bool deserializeCommand(const RawData &rawData, Command &cmdOut) = 0;

  /**
   * @brief Checks a received command frame and copies out its packed command
   *        without decoding it.
   *
   * Used to queue a command cheaply and decode it later. Unlike
   * deserializeCommand(), the parameters are left in their encoded form.
   *
   * @param frame One complete received frame.
   * @param payloadOut Receives the packed command: the commandType followed
   *        by the encoded parameters, the input CommandPacker::unpack() reads.
   * @param outCapacity Size of `payloadOut` in bytes. Implementations must
   *        never write more than this.
   * @param payloadSizeOut Receives the number of bytes written to
   *        `payloadOut`.
   * @param seqNum Receives the command's sequence number.
   * @return true if `frame` is a valid command frame whose packed command fits
   *         in `outCapacity` bytes; false otherwise, with nothing written to
   *         `payloadOut`.
   */
  virtual bool extractCommandPayload(const RawData &frame, uint8_t *payloadOut,
                                     size_t outCapacity,
                                     uint8_t &payloadSizeOut,
                                     uint8_t &seqNum) = 0;

  /**
   * @brief Encodes a response to a command into a frame.
   *
   * @param response The response, including the command's sequence number.
   * @return The frame, or a frame with size 0 if it can't be encoded.
   */
  virtual SerializedData serializeResponse(const CommandResponse &response) = 0;

  /**
   * @brief Decodes a received response frame.
   *
   * @param rawData One complete received frame.
   * @param responseOut Receives the response.
   * @return true if `rawData` is a valid response frame; false otherwise.
   */
  virtual bool deserializeResponse(const RawData &rawData,
                                   CommandResponse &responseOut) = 0;

  /**
   * @brief Encodes a telemetry value into a frame.
   *
   * @param telemetry The value and the ID of the device it comes from.
   * @return The frame, or a frame with size 0 if it can't be encoded.
   */
  virtual SerializedData serializeTelemetry(const Telemetry &telemetry) = 0;

  /**
   * @brief Decodes a received telemetry frame.
   *
   * @param rawData One complete received frame.
   * @param telemetryOut Receives the telemetry value.
   * @return true if `rawData` is a valid telemetry frame; false otherwise.
   */
  virtual bool deserializeTelemetry(const RawData &rawData,
                                    Telemetry &telemetryOut) = 0;

  /**
   * @brief Encodes a setting into a frame.
   *
   * @param setting The setting's ID and value.
   * @return The frame, or a frame with size 0 if it can't be encoded.
   */
  virtual SerializedData serializeSetting(const SettingsData &setting) = 0;

  /**
   * @brief Decodes a received setting frame.
   *
   * @param rawData One complete received frame.
   * @param settingOut Receives the setting.
   * @return true if `rawData` is a valid setting frame; false otherwise.
   */
  virtual bool deserializeSetting(const RawData &rawData,
                                  SettingsData &settingOut) = 0;

  /**
   * @brief Computes the integrity check value for a sequence of bytes.
   *
   * This is the value the encoder appends to each frame and checks when
   * decoding. BinaryEncoder computes a CRC-8.
   *
   * @param rawData The bytes to check.
   * @return The check value.
   */
  virtual uint8_t computeIntegrityCode(const RawData &rawData) = 0;
};
