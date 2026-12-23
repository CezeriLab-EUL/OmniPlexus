//
// Created by dunamis on 25/02/2026.
//

#pragma once

#include "autogen/shared/CommandPacker.h"
#include "opx/shared/core/TransportManager.h"
#include "opx/shared/core/ValueSource.h"
#include "opx/shared/core/platform.h" // IWYU pragma: keep
#include "opx/shared/interfaces/IEncoder.h"
#include "opx/shared/interfaces/IMutex.h"
#include "opx/shared/interfaces/IPlatformClock.h"
#include "opx/shared/types/ProtocolTypes.h"
#include "opx/shared/utils/CommandQueue.h"
#include "opx/shared/utils/Logger.h"
#include "opx/shared/utils/PendingAckQueue.h"
#include "opx/shared/utils/ResponseQueue.h"

/**
 * @brief Used by OpxDevice and OpxSession to send and receive commands,
 *        responses, telemetry and settings; you don't normally create one.
 *
 * On a device you can reach it through OpxDevice::comms() for things the
 * facade doesn't offer, such as sending a command with `requiresAck`.
 *
 * It holds three queues: received commands waiting for processCommands(),
 * received responses waiting for processResponses(), and sent commands
 * waiting for an acknowledgement. It uses an IEncoder (BinaryEncoder) to
 * turn values into frames and back, and a TransportManager to reach the
 * transports; it owns neither.
 *
 * @par How received frames flow
 * listen() polls every transport. Each complete frame is checked and decoded
 * first. It is dropped with a log if it is empty, has an invalid frame type
 * or doesn't decode, if it is a command whose size doesn't match its command
 * type, or if it is a response with the local TIMEOUT status. The forward
 * callback then sees the frame, and then:
 * - a command is queued; processCommands() unpacks it and calls the command
 *   callback;
 * - a response is matched with the command waiting for it (see
 *   onResponseReceived()) and queued; processResponses() calls the response
 *   callback;
 * - telemetry and settings are passed to their callbacks at once, inside
 *   listen().
 *
 * @par Threads and locks
 * The constructor takes two optional locks: listen() holds the listen lock,
 * and every send function holds the send lock. So one thread can listen
 * while another processes and sends. Without locks, call everything from
 * one thread.
 * - The forward, telemetry and setting callbacks run inside listen(), with
 *   the listen lock held. They may send, but must not call listen() or
 *   remove a transport.
 * - The command and response callbacks, including TIMEOUT responses, run
 *   inside processCommands() and processResponses(), on the thread that
 *   calls them, with no lock held. They may send.
 * - Take the locks in the order listen, then send. Never call listen()
 *   while holding the send lock: another thread may hold the listen lock
 *   and be waiting for the send lock. OmniPlexus's locks aren't recursive.
 * - No callback may destroy this object.
 * - Set the callbacks before other threads start calling listen() or the
 *   process functions; the setters aren't synchronised with them.
 *
 * @par Default transport
 * Send functions given no transport ID, or
 * ProtocolConstants::TRANSPORT_ID_DEFAULT, use the default transport: the
 * transport of the last command or response that processCommands() or
 * processResponses() passed to a callback. Until there has been one, it is
 * the first registered transport (TransportManager::firstActiveID()). So a
 * reply sent from the command callback goes back where the command came
 * from. Telemetry, settings and TIMEOUT responses don't change it. If that
 * transport has since been removed, the first registered transport is used
 * instead.
 *
 * @keywords ACK, sequence number, forwarding, routing
 */
class CommunicationManager {
public:
  /// Called by processCommands() for each received command, on the thread
  /// that calls processCommands(). `seqNum` is
  /// ProtocolConstants::SEQ_NUM_FIRE_AND_FORGET (0) if the sender isn't
  /// waiting for an acknowledgement; otherwise pass it to sendResponse().
  /// `sourceTransportID` is the transport the command came from, and
  /// `context` the pointer given to onCommandReceived().
  using CommandCallback = void (*)(const Command &cmd, const uint8_t &seqNum,
                                   uint8_t sourceTransportID, void *context);
  /// Called by processResponses(), on the thread that calls it, for each
  /// received response and for each acked command that timed out (status
  /// ProtocolConstants::ResponseStatus::TIMEOUT). `sourceTransportID` is the
  /// transport the response came from or, for a timeout, the one the command
  /// was sent on. `context` is the pointer given to onResponseReceived().
  using CommandResponseCallback = void (*)(const CommandResponse &response,
                                           uint8_t sourceTransportID,
                                           void *context);
  /// Called inside listen(), with the listen lock held, for each telemetry
  /// frame that decodes. `sourceTransportID` is the transport it came from,
  /// and `context` the pointer given to onTelemetryReceived().
  using TelemetryCallback = void (*)(const Telemetry &telemetry,
                                     uint8_t sourceTransportID, void *context);
  /// Called inside listen(), with the listen lock held, for each setting
  /// frame that decodes. `sourceTransportID` is the transport it came from,
  /// and `context` the pointer given to onSettingReceived().
  using SettingCallback = void (*)(const SettingsData &setting,
                                   uint8_t sourceTransportID, void *context);
  /// Called inside listen(), with the listen lock held, for every received
  /// frame that passes the checks and decodes (see "How received frames
  /// flow" in the class description), before it is handled. `frame` holds the
  /// frame as received and the ID of the transport it came from; `context`
  /// is the pointer given to onForwardFrame(). OpxDevice uses it to pass
  /// frames on to other transports.
  using ForwardCallback = void (*)(const TaggedFrame &frame, void *context);

private:
  IEncoder *encoder;
  TransportManager *transportManager;
  // The default transport (see the class comment). Written by
  // processCommands()/processResponses() and read by resolveTransportID(),
  // both under the send lock.
  uint8_t lastSourceTransportID = ProtocolConstants::TRANSPORT_ID_DEFAULT;
  CommandQueue queue;
  ResponseQueue responseQueue;
  PendingAckQueue pendingAcks;
  uint8_t nextSeqNum = ProtocolConstants::SEQ_NUM_MIN;
  CommandCallback callback = nullptr;
  CommandResponseCallback responseCallback = nullptr;
  TelemetryCallback telemetryCallback = nullptr;
  SettingCallback settingCallback = nullptr;
  ForwardCallback forwardCallback = nullptr;
  void *callbackContext = nullptr;
  void *responseCallbackContext = nullptr;
  void *telemetryCallbackContext = nullptr;
  void *settingCallbackContext = nullptr;
  void *forwardCallbackContext = nullptr;
  IMutex *sendMutex = nullptr;
  IMutex *listenMutex = nullptr;
  IPlatformClock *clock = nullptr;

  // Locks for its lifetime; a nullptr mutex means no locking.
  struct MutexGuard {
    IMutex *mutex;

    explicit MutexGuard(IMutex *m) : mutex(m) {
      if (mutex)
        mutex->lock();
    }

    ~MutexGuard() {
      if (mutex)
        mutex->unlock();
    }
  };

  // TransportManager's frame callback; `context` is this object.
  static void onFrameReceivedStatic(const TaggedFrame &tagged, void *context) {
    static_cast<CommunicationManager *>(context)->onFrameReceived(tagged);
  }

  // Checks that a command's packed bytes (commandType first, seqNum already
  // removed) have exactly the length CommandPacker gives for its type. This
  // is the same rule AbstractTransport uses to find where a COMMAND frame
  // ends in a byte stream, so frames from transports that deliver whole
  // frames (HTTP) are held to it too.
  static bool hasExpectedCommandSize(const uint8_t *packed, uint8_t size) {
    if (size < 2) {
      return false;
    }
    const uint16_t commandType = static_cast<uint16_t>(packed[0]) |
                                 (static_cast<uint16_t>(packed[1]) << 8);
    const uint8_t packedSize = CommandPacker::packedSize(commandType);

    if (packedSize == ProtocolConstants::STRING_SENTINEL) {
      // stringParamOffset() counts from the start of the frame payload, which
      // begins with seqNum, so the typeAndSize byte is at offset - 1 here. It
      // must come after the seqNum and commandType (the command preamble).
      const uint8_t offset = CommandPacker::stringParamOffset(commandType);
      if (offset < ProtocolConstants::COMMAND_PREAMBLE_SIZE ||
          offset - 1 >= size) {
        return false;
      }
      ValueSource temp;
      temp.setTypeAndSizeRaw(packed[offset - 1]);
      return size == offset + temp.getDataSize();
    }

    // Unknown types (packedSize 0) carry only the commandType, as in
    // AbstractTransport.
    const uint8_t expected = (packedSize >= 2) ? packedSize : 2;
    return size == expected;
  }

  void onFrameReceived(const TaggedFrame &tagged) {
    const RawData &frame = tagged.frame;

    // Check the size first: everything below reads frame.data[0].
    if (frame.size == 0) {
      LOG(LogLevel::OP_WARNING, "Received empty frame, discarding");
      return;
    }

    // Every frame is checked, and decoded once, before forwarding: a frame
    // that fails is neither handled here nor passed on to another transport.
    // Frames that pass are forwarded as received.
    if (!ProtocolConstants::isValidFrameType(frame.data[0])) {
      LOG(LogLevel::OP_WARNING, "Received frame with invalid type, discarding");
      return;
    }

    const ProtocolConstants::FrameType frameType =
        ProtocolConstants::decodeType(frame.data[0]);

    PackedCommand packed;
    CommandResponse response;
    Telemetry telemetry;
    SettingsData setting;
    if (frameType == ProtocolConstants::FrameType::COMMAND) {
      if (!encoder->extractCommandPayload(frame, packed.bytes,
                                          sizeof(packed.bytes), packed.size,
                                          packed.seqNum)) {
        LOG(LogLevel::OP_ERROR, "Failed to extract command payload from frame");
        return;
      }
      if (!hasExpectedCommandSize(packed.bytes, packed.size)) {
        LOG(LogLevel::OP_ERROR,
            "Command frame size doesn't match its command type, discarding");
        return;
      }
    } else if (frameType == ProtocolConstants::FrameType::RESPONSE) {
      if (!encoder->deserializeResponse(frame, response)) {
        LOG(LogLevel::OP_ERROR, "Failed to deserialize response");
        return;
      }
      if (response.status == ProtocolConstants::ResponseStatus::TIMEOUT) {
        // TIMEOUT is reported locally only; a peer must never send it.
        LOG(LogLevel::OP_WARNING,
            "Received response with the local TIMEOUT status, discarding");
        return;
      }
    } else if (frameType == ProtocolConstants::FrameType::TELEMETRY) {
      if (!encoder->deserializeTelemetry(frame, telemetry)) {
        LOG(LogLevel::OP_ERROR, "Failed to deserialize telemetry");
        return;
      }
    } else if (frameType == ProtocolConstants::FrameType::SETTING) {
      if (!encoder->deserializeSetting(frame, setting)) {
        LOG(LogLevel::OP_ERROR, "Failed to deserialize setting");
        return;
      }
    } else {
      LOG(LogLevel::OP_WARNING, "Received frame with invalid type, discarding");
      return;
    }

    if (forwardCallback) {
      forwardCallback(tagged, forwardCallbackContext);
    }

    // Everything below was decoded and checked above.
    if (frameType == ProtocolConstants::FrameType::COMMAND) {
      packed.sourceTransportID = tagged.transportID;
      queue.push(packed);
    } else if (frameType == ProtocolConstants::FrameType::RESPONSE) {
      if (response.seqNum != ProtocolConstants::SEQ_NUM_FIRE_AND_FORGET &&
          !pendingAcks.resolve(response.seqNum, response.commandType)) {
        // Late (already reported as TIMEOUT), duplicate, or not ours.
        LOG(LogLevel::OP_DEBUG,
            "Response matches no pending command, discarding");
      } else {
        responseQueue.push(response, tagged.transportID);
      }
    } else if (frameType == ProtocolConstants::FrameType::TELEMETRY) {
      if (telemetryCallback) {
        telemetryCallback(telemetry, tagged.transportID,
                          telemetryCallbackContext);
      } else {
        LOG(LogLevel::OP_WARNING,
            "Telemetry received but no callback registered");
      }
    } else {
      if (settingCallback) {
        settingCallback(setting, tagged.transportID, settingCallbackContext);
      } else {
        LOG(LogLevel::OP_WARNING,
            "Setting received but no callback registered");
      }
    }
  }

  // Picks the transport for a send; call it with the send lock held. An
  // explicit ID is returned unchanged, even if no transport has it (the send
  // then fails). For TRANSPORT_ID_DEFAULT: the transport of the last command
  // or response if it is still registered, else the first active one, else
  // TRANSPORT_ID_DEFAULT.
  uint8_t resolveTransportID(uint8_t requested) {
    if (requested != ProtocolConstants::TRANSPORT_ID_DEFAULT) {
      return requested;
    }
    if (lastSourceTransportID != ProtocolConstants::TRANSPORT_ID_DEFAULT &&
        transportManager->get(lastSourceTransportID) != nullptr) {
      return lastSourceTransportID;
    }
    return transportManager->firstActiveID();
  }

  bool doDispatchCommand(const Command &cmd, uint8_t transportID,
                         bool requiresAck) {
    if (!encoder) {
      LOG(LogLevel::OP_ERROR, "Communication manager not initialized");
      return false;
    }

    const uint8_t resolvedID = resolveTransportID(transportID);
    if (resolvedID == ProtocolConstants::TRANSPORT_ID_DEFAULT) {
      LOG(LogLevel::OP_ERROR, "No active transport to dispatch to");
      return false;
    }

    uint8_t seqNum = ProtocolConstants::SEQ_NUM_FIRE_AND_FORGET;

    if (requiresAck) {
      if (pendingAcks.isFull()) {
        LOG(LogLevel::OP_WARNING,
            "Pending ACK queue full, can't dispatch acknowledgeable command");
        return false;
      }
      seqNum = nextSeqNum;
      nextSeqNum = (nextSeqNum >= ProtocolConstants::SEQ_NUM_MAX)
                       ? ProtocolConstants::SEQ_NUM_MIN
                       : nextSeqNum + 1;

      const uint32_t sentAtMs = clock ? clock->millis() : 0;
      pendingAcks.push({seqNum, cmd.commandType, sentAtMs, resolvedID});
    }

    const SerializedData frame = encoder->serializeCommand(cmd, seqNum);

    if (frame.size == 0) {
      LOG(LogLevel::OP_ERROR, "Failed to serialize command");
      if (requiresAck) {
        pendingAcks.resolve(seqNum, cmd.commandType);
      }
      return false;
    }

    if (!transportManager->send(frame, resolvedID)) {
      // Nothing was sent, so no acknowledgement can come: stop waiting.
      if (requiresAck) {
        pendingAcks.resolve(seqNum, cmd.commandType);
      }
      return false;
    }
    return true;
  }

  // Removes pending acknowledgements older than ACK_TIMEOUT_MS and reports
  // each one to the response callback as a TIMEOUT response. The queue
  // releases its lock before each callback.
  void expirePendingAcks() {
    if (!clock) {
      return;
    }
    PendingAckEntry expired;
    while (pendingAcks.popExpired(*clock, static_cast<uint32_t>(ACK_TIMEOUT_MS),
                                  expired)) {
      LOG(LogLevel::OP_WARNING, "Command not acknowledged in time");
      if (responseCallback) {
        CommandResponse timeout;
        timeout.seqNum = expired.seqNum;
        timeout.commandType = expired.commandType;
        timeout.status = ProtocolConstants::ResponseStatus::TIMEOUT;
        responseCallback(timeout, expired.transportID, responseCallbackContext);
      }
    }
  }

  bool doDispatchTelemetry(const Telemetry &value, uint8_t transportID,
                           bool toAll) {
    if (!encoder) {
      LOG(LogLevel::OP_ERROR, "Communication manager not initialized");
      return false;
    }

    const SerializedData frame = encoder->serializeTelemetry(value);
    if (frame.size == 0) {
      LOG(LogLevel::OP_ERROR, "Failed to serialize telemetry");
      return false;
    }

    // Like dispatchCommandToAll(): no default transport to pick.
    if (toAll) {
      return transportManager->sendToAll(frame);
    }

    const uint8_t resolvedID = resolveTransportID(transportID);
    if (resolvedID == ProtocolConstants::TRANSPORT_ID_DEFAULT) {
      LOG(LogLevel::OP_ERROR, "No active transport to dispatch to");
      return false;
    }

    return transportManager->send(frame, resolvedID);
  }

  bool doDispatchResponse(const CommandResponse &response,
                          uint8_t transportID) {
    if (!encoder) {
      LOG(LogLevel::OP_ERROR, "Communication manager not initialized");
      return false;
    }

    const uint8_t resolvedID = resolveTransportID(transportID);
    if (resolvedID == ProtocolConstants::TRANSPORT_ID_DEFAULT) {
      LOG(LogLevel::OP_ERROR, "No active transport to dispatch to");
      return false;
    }

    const SerializedData frame = encoder->serializeResponse(response);

    if (frame.size == 0) {
      LOG(LogLevel::OP_ERROR, "Failed to serialize response");
      return false;
    }

    return transportManager->send(frame, resolvedID);
  }

public:
  /**
   * @brief Creates a manager that sends and receives through a
   *        TransportManager.
   *
   * It registers itself as the TransportManager's frame callback, replacing
   * any other.
   *
   * @param encoder Turns values into frames and back. Not owned; it must
   *        outlive this object. If it is nullptr, the send functions and
   *        listen() log an error and do nothing.
   * @param transportManager The transports to use. Not owned; it must
   *        outlive this object and must not be nullptr.
   * @param sendMutex Lock held by every send function, or nullptr if
   *        everything runs on one thread.
   * @param listenMutex Lock held by listen(), or nullptr if everything runs
   *        on one thread.
   */
  CommunicationManager(IEncoder *encoder, TransportManager *transportManager,
                       IMutex *sendMutex = nullptr,
                       IMutex *listenMutex = nullptr)
      : encoder(encoder), transportManager(transportManager),
        sendMutex(sendMutex), listenMutex(listenMutex) {
    transportManager->onFrameReceived(onFrameReceivedStatic, this);
  }

  /**
   * @brief Sets the clock used to time out unacknowledged commands.
   *
   * OpxDevice and OpxSession pass their own clock. Without a clock, commands
   * sent with `requiresAck` are never timed out.
   *
   * @param c The clock, or nullptr to stop timing out.
   */
  void setClock(IPlatformClock *c) { clock = c; }

  /**
   * @brief Sets the function processCommands() calls for each command.
   *
   * Without one, processCommands() leaves commands queued and logs a
   * warning; once the queue is full, the oldest commands are dropped.
   *
   * @param cb The function, or nullptr; replaces any previous one.
   * @param context Pointer passed back to `cb` on every call.
   */
  void onCommandReceived(CommandCallback cb, void *context = nullptr) {
    callback = cb;
    callbackContext = context;
  }

  /**
   * @brief Sets the function processResponses() calls for each response.
   *
   * It receives the responses that arrive and, for a command sent with
   * `requiresAck` that got no response within `ACK_TIMEOUT_MS` (Config.h), a
   * response with ProtocolConstants::ResponseStatus::TIMEOUT. For a timeout,
   * `sourceTransportID` is the transport the command was sent on. Each acked
   * command gets at most one of the two: a response arriving after its
   * timeout is dropped. It gets none only if its response arrives while the
   * response queue is full; that response is dropped with a warning.
   *
   * @param cb The function; replaces any previous one.
   * @param context Pointer passed back to `cb` on every call.
   */
  void onResponseReceived(CommandResponseCallback cb, void *context = nullptr) {
    responseCallback = cb;
    responseCallbackContext = context;
  }

  /**
   * @brief Sets the function listen() calls for each telemetry value
   *        received.
   *
   * Without one, each telemetry frame is dropped with a warning.
   *
   * @param cb The function, or nullptr; replaces any previous one.
   * @param context Pointer passed back to `cb` on every call.
   */
  void onTelemetryReceived(TelemetryCallback cb, void *context = nullptr) {
    telemetryCallback = cb;
    telemetryCallbackContext = context;
  }

  /**
   * @brief Sets the function listen() calls for each setting value received.
   *
   * Without one, each setting frame is dropped with a warning.
   *
   * @param cb The function, or nullptr; replaces any previous one.
   * @param context Pointer passed back to `cb` on every call.
   */
  void onSettingReceived(SettingCallback cb, void *context = nullptr) {
    settingCallback = cb;
    settingCallbackContext = context;
  }

  /**
   * @brief Sets the function listen() calls with every received frame before
   *        handling it.
   *
   * Without one, frames are only handled, not forwarded.
   *
   * @param cb The function, or nullptr; replaces any previous one.
   * @param context Pointer passed back to `cb` on every call.
   */
  void onForwardFrame(ForwardCallback cb, void *context = nullptr) {
    forwardCallback = cb;
    forwardCallbackContext = context;
  }

  /**
   * @brief Sends a command through the default transport.
   *
   * The default transport is explained in the class description.
   *
   * With `requiresAck`, the command gets a sequence number and is tracked
   * until its response arrives or `ACK_TIMEOUT_MS` (Config.h) passes; either
   * way, the response callback gets one response for it (see
   * onResponseReceived()). At most `PENDING_ACK_CAPACITY` commands can wait
   * at once; when that many are waiting, the command isn't sent. There are no
   * automatic retries.
   *
   * Over HTTP, an acked command currently always times out: the receiving
   * side is in the HTTP server role, which can't send its response back.
   *
   * @param cmd The command.
   * @param requiresAck Whether to track the command's acknowledgement.
   * @return true if the command was sent; false if it couldn't be encoded or
   *         sent, or too many acked commands are waiting.
   */
  bool dispatch(const Command &cmd, bool requiresAck = false) {
    MutexGuard guard(sendMutex);
    return doDispatchCommand(cmd, ProtocolConstants::TRANSPORT_ID_DEFAULT,
                             requiresAck);
  }

  /**
   * @brief Sends a command through the transport with an ID.
   *
   * Works like dispatch(const Command &, bool), including `requiresAck`.
   *
   * @param cmd The command.
   * @param transportID The transport's ID, or
   *        ProtocolConstants::TRANSPORT_ID_DEFAULT for the default one.
   * @param requiresAck Whether to track the command's acknowledgement.
   * @return true if the command was sent; false otherwise.
   */
  bool dispatch(const Command &cmd, uint8_t transportID,
                bool requiresAck = false) {
    MutexGuard guard(sendMutex);
    return doDispatchCommand(cmd, transportID, requiresAck);
  }

  /**
   * @brief Sends a telemetry value through the default transport.
   *
   * @param value The value.
   * @return true if it was sent; false if it couldn't be encoded, no
   *         transport is registered, or the send failed.
   */
  bool dispatchTelemetry(const Telemetry &value) {
    MutexGuard guard(sendMutex);
    return doDispatchTelemetry(value, ProtocolConstants::TRANSPORT_ID_DEFAULT,
                               false);
  }

  /**
   * @brief Sends a telemetry value through the transport with an ID.
   *
   * @param value The value.
   * @param transportID The transport's ID, or
   *        ProtocolConstants::TRANSPORT_ID_DEFAULT for the default one.
   * @return true if it was sent; false otherwise, as for
   *         dispatchTelemetry(const Telemetry &).
   */
  bool dispatchTelemetry(const Telemetry &value, uint8_t transportID) {
    MutexGuard guard(sendMutex);
    return doDispatchTelemetry(value, transportID, false);
  }

  /**
   * @brief Sends a telemetry value through every registered transport.
   *
   * It is sent through every transport even if one of them fails.
   *
   * @param value The value.
   * @return true if every send succeeded, including when no transport is
   *         registered; false if it couldn't be encoded or any send failed.
   */
  bool dispatchTelemetryToAll(const Telemetry &value) {
    MutexGuard guard(sendMutex);
    return doDispatchTelemetry(value, ProtocolConstants::TRANSPORT_ID_DEFAULT,
                               true);
  }

  /**
   * @brief Sends a command through every registered transport, without
   *        tracking an acknowledgement.
   *
   * It is sent through every transport even if one of them fails.
   *
   * @param cmd The command.
   * @return true if every send succeeded, including when no transport is
   *         registered; false if it couldn't be encoded or any send failed.
   */
  bool dispatchCommandToAll(const Command &cmd) {
    MutexGuard guard(sendMutex);
    if (!encoder) {
      LOG(LogLevel::OP_ERROR, "Communication manager not initialized");
      return false;
    }
    const SerializedData frame = encoder->serializeCommand(
        cmd, ProtocolConstants::SEQ_NUM_FIRE_AND_FORGET);
    if (frame.size == 0) {
      LOG(LogLevel::OP_ERROR, "Failed to serialize command");
      return false;
    }
    return transportManager->sendToAll(frame);
  }

  /**
   * @brief Sends a setting's value through a transport.
   *
   * @param setting The setting.
   * @param transportID The transport's ID; by default, or with
   *        ProtocolConstants::TRANSPORT_ID_DEFAULT, the default transport.
   * @return true if it was sent; false if it couldn't be encoded, no
   *         transport is registered, or the send failed.
   */
  bool dispatchSetting(
      const SettingsData &setting,
      uint8_t transportID = ProtocolConstants::TRANSPORT_ID_DEFAULT) {
    MutexGuard guard(sendMutex);
    if (!encoder) {
      LOG(LogLevel::OP_ERROR, "Communication manager not initialized");
      return false;
    }

    const uint8_t resolvedID = resolveTransportID(transportID);
    if (resolvedID == ProtocolConstants::TRANSPORT_ID_DEFAULT) {
      LOG(LogLevel::OP_ERROR, "No active transport to dispatch to");
      return false;
    }

    const SerializedData frame = encoder->serializeSetting(setting);
    if (frame.size == 0) {
      LOG(LogLevel::OP_ERROR, "Failed to serialize setting");
      return false;
    }

    return transportManager->send(frame, resolvedID);
  }

  /**
   * @brief Sends a setting's value through every registered transport.
   *
   * It is sent through every transport even if one of them fails.
   *
   * @param setting The setting.
   * @return true if every send succeeded, including when no transport is
   *         registered; false if it couldn't be encoded or any send failed.
   */
  bool dispatchSettingToAll(const SettingsData &setting) {
    MutexGuard guard(sendMutex);
    if (!encoder) {
      LOG(LogLevel::OP_ERROR, "Communication manager not initialized");
      return false;
    }
    const SerializedData frame = encoder->serializeSetting(setting);
    if (frame.size == 0) {
      LOG(LogLevel::OP_ERROR, "Failed to serialize setting");
      return false;
    }
    return transportManager->sendToAll(frame);
  }

  /**
   * @brief Answers a received command through the default transport.
   *
   * Called from the command callback, the default transport is the one the
   * command came from. Works like sendResponse(const CommandResponse &) with
   * a response made of these values.
   *
   * @param seqNum The `seqNum` the command callback received.
   * @param commandType The command's type.
   * @param status The result.
   * @return true if it was sent; false if it couldn't be encoded, no
   *         transport is registered, or the send failed.
   */
  bool sendResponse(uint8_t seqNum, uint16_t commandType,
                    ProtocolConstants::ResponseStatus status) {
    CommandResponse response;
    response.seqNum = seqNum;
    response.commandType = commandType;
    response.status = status;
    return sendResponse(response);
  }

  /**
   * @brief Sends a response through the default transport.
   *
   * @param response The response.
   * @return true if it was sent; false if it couldn't be encoded, no
   *         transport is registered, or the send failed.
   */
  bool sendResponse(const CommandResponse &response) {
    MutexGuard guard(sendMutex);
    return doDispatchResponse(response,
                              ProtocolConstants::TRANSPORT_ID_DEFAULT);
  }

  /**
   * @brief Sends a response through the transport with an ID.
   *
   * @param response The response.
   * @param transportID The transport's ID, or
   *        ProtocolConstants::TRANSPORT_ID_DEFAULT for the default one.
   * @return true if it was sent; false otherwise, as for
   *         sendResponse(const CommandResponse &).
   */
  bool sendResponse(const CommandResponse &response, uint8_t transportID) {
    MutexGuard guard(sendMutex);
    return doDispatchResponse(response, transportID);
  }

  /**
   * @brief Reads from every transport once and handles the frames that are
   *        complete.
   *
   * It holds the listen lock while it runs. Each call handles at most one
   * frame per transport, so call it often (OpxDevice's listen task or
   * update(), and OpxSession's listener thread, do). The forward, telemetry
   * and setting callbacks run inside it; commands and responses are only
   * queued.
   */
  void listen() {
    MutexGuard guard(listenMutex);

    if (!encoder) {
      LOG(LogLevel::OP_ERROR, "Communication manager not initialized");
      return;
    }

    transportManager->listen();
  }

  /**
   * @brief Passes the queued commands to the command callback, oldest first.
   *
   * Call it regularly from the thread that should run the command callback
   * (OpxDevice::update() and OpxSession's processing thread do). It runs
   * until the queue is empty, including commands that listen() queues on
   * another thread meanwhile. A command that can't be unpacked is logged
   * and skipped. Each command it passes on makes its transport the default
   * one. Without a callback it passes nothing on and logs a warning if
   * commands are waiting.
   */
  void processCommands() {
    if (!callback) {
      if (!queue.isEmpty()) {
        LOG(LogLevel::OP_WARNING, "Commands queued but no callback registered");
      }
      return;
    }

    PackedCommand packed;
    while (queue.pop(packed)) {
      Command cmd;
      if (!CommandPacker::unpack(packed.bytes, packed.size, cmd)) {
        LOG(LogLevel::OP_ERROR, "Failed to unpack command from queue");
        continue;
      }
      {
        // Same lock as the reads in resolveTransportID(); released before
        // the callback, which may send.
        MutexGuard guard(sendMutex);
        lastSourceTransportID = packed.sourceTransportID;
      }
      callback(cmd, packed.seqNum, packed.sourceTransportID, callbackContext);
    }
  }

  /**
   * @brief Times out overdue acknowledgements, then delivers the received
   *        responses to the response callback.
   *
   * Call it regularly from the thread that should run the response callback
   * (OpxDevice::update() and OpxSession's processing thread do). Timeouts
   * are only reported while it runs, so a response can be reported a little
   * later than `ACK_TIMEOUT_MS`.
   *
   * Each response it passes on, except a timeout, makes its transport the
   * default one. Without a response callback, timeouts are still removed
   * (and logged) but not reported, and responses stay queued with a warning.
   */
  void processResponses() {
    expirePendingAcks();
    if (!responseCallback) {
      if (!responseQueue.isEmpty()) {
        LOG(LogLevel::OP_WARNING,
            "Responses queued but no callback registered");
      }
      return;
    }
    QueuedResponse queued;
    while (responseQueue.pop(queued)) {
      {
        // Same lock as the reads in resolveTransportID(); released before
        // the callback, which may send.
        MutexGuard guard(sendMutex);
        lastSourceTransportID = queued.sourceTransportID;
      }
      responseCallback(queued.response, queued.sourceTransportID,
                       responseCallbackContext);
    }
  }

  /**
   * @brief Returns how many received commands are waiting for
   *        processCommands().
   *
   * This isn't the number of sent commands waiting for an acknowledgement.
   *
   * @return The number of queued commands, from 0 to
   *         `COMMAND_QUEUE_CAPACITY` (Config.h).
   */
  uint8_t queuedCommandCount() const { return queue.size(); }

  /**
   * @brief Discards the received commands waiting for processCommands().
   */
  void flushQueue() { queue.clear(); }

  /**
   * @brief Discards the received responses waiting for processResponses().
   *
   * Their commands were already matched when the responses arrived, so the
   * response callback gets neither these responses nor a timeout for them.
   */
  void flushResponseQueue() { responseQueue.clear(); }
};
