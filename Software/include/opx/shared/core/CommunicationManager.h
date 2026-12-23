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

class CommunicationManager {
public:
  using CommandCallback = void (*)(const Command &cmd, const uint8_t &seqNum,
                                   uint8_t sourceTransportID, void *context);
  using CommandResponseCallback = void (*)(const CommandResponse &response,
                                           uint8_t sourceTransportID,
                                           void *context);
  using TelemetryCallback = void (*)(const Telemetry &telemetry,
                                     uint8_t sourceTransportID, void *context);
  using SettingCallback = void (*)(const SettingsData &setting,
                                   uint8_t sourceTransportID, void *context);
  using ForwardCallback = void (*)(const TaggedFrame &frame, void *context);

private:
  IEncoder *encoder;
  TransportManager *transportManager;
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

    // Frames with an invalid type, and COMMAND frames that fail their checks,
    // are dropped before forwarding, so they are neither handled here nor
    // passed on to another transport. Other frames are forwarded as received.
    if (!ProtocolConstants::isValidFrameType(frame.data[0])) {
      LOG(LogLevel::OP_WARNING, "Received frame with invalid type, discarding");
      return;
    }

    const ProtocolConstants::FrameType frameType =
        ProtocolConstants::decodeType(frame.data[0]);

    PackedCommand packed;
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
    }

    if (forwardCallback) {
      forwardCallback(tagged, forwardCallbackContext);
    }

    if (frameType == ProtocolConstants::FrameType::COMMAND) {
      // Already extracted and checked above.
      packed.sourceTransportID = tagged.transportID;
      queue.push(packed);
    } else if (frameType == ProtocolConstants::FrameType::RESPONSE) {
      CommandResponse response;
      if (encoder->deserializeResponse(frame, response)) {
        if (response.status == ProtocolConstants::ResponseStatus::TIMEOUT) {
          // TIMEOUT is reported locally only; a peer must never send it.
          LOG(LogLevel::OP_WARNING,
              "Received response with the local TIMEOUT status, discarding");
        } else if (response.seqNum !=
                       ProtocolConstants::SEQ_NUM_FIRE_AND_FORGET &&
                   !pendingAcks.resolve(response.seqNum,
                                        response.commandType)) {
          // Late (already reported as TIMEOUT), duplicate, or not ours.
          LOG(LogLevel::OP_DEBUG,
              "Response matches no pending command, discarding");
        } else {
          responseQueue.push(response, tagged.transportID);
        }
      } else {
        LOG(LogLevel::OP_ERROR, "Failed to deserialize response");
      }
    } else if (frameType == ProtocolConstants::FrameType::TELEMETRY) {
      Telemetry telemetry;
      if (encoder->deserializeTelemetry(frame, telemetry)) {
        if (telemetryCallback) {
          telemetryCallback(telemetry, tagged.transportID,
                            telemetryCallbackContext);
        } else {
          LOG(LogLevel::OP_WARNING,
              "Telemetry received but no callback registered");
        }
      } else {
        LOG(LogLevel::OP_ERROR, "Failed to deserialize telemetry");
      }
    } else if (frameType == ProtocolConstants::FrameType::SETTING) {
      SettingsData setting;
      if (encoder->deserializeSetting(tagged.frame, setting)) {
        if (settingCallback) {
          settingCallback(setting, tagged.transportID, settingCallbackContext);
        } else {
          LOG(LogLevel::OP_WARNING,
              "Setting received but no callback registered");
        }
      } else {
        LOG(LogLevel::OP_ERROR, "Failed to deserialize setting");
      }
    } else {
      LOG(LogLevel::OP_WARNING, "Received frame with invalid type, discarding");
    }
  }

  bool doDispatchCommand(const Command &cmd, uint8_t transportID,
                         bool requiresAck) {
    if (!encoder || !transportManager) {
      LOG(LogLevel::OP_ERROR, "Communication manager not initialized");
      return false;
    }

    uint8_t resolvedID =
        (transportID == ProtocolConstants::TRANSPORT_ID_DEFAULT)
            ? lastSourceTransportID
            : transportID;

    if (resolvedID == ProtocolConstants::TRANSPORT_ID_DEFAULT) {
      resolvedID = transportManager->firstActiveID();
      if (resolvedID == ProtocolConstants::TRANSPORT_ID_DEFAULT) {
        LOG(LogLevel::OP_ERROR, "No active transport to dispatch to");
        return false;
      }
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
    if (!encoder || !transportManager) {
      LOG(LogLevel::OP_ERROR, "Communication manager not initialized");
      return false;
    }

    uint8_t resolvedID =
        (transportID == ProtocolConstants::TRANSPORT_ID_DEFAULT)
            ? lastSourceTransportID
            : transportID;

    if (resolvedID == ProtocolConstants::TRANSPORT_ID_DEFAULT) {
      resolvedID = transportManager->firstActiveID();
      if (resolvedID == ProtocolConstants::TRANSPORT_ID_DEFAULT) {
        LOG(LogLevel::OP_ERROR, "No active transport to dispatch to");
        return false;
      }
    }

    const SerializedData frame = encoder->serializeTelemetry(value);
    if (frame.size == 0) {
      LOG(LogLevel::OP_ERROR, "Failed to serialize telemetry");
      return false;
    }

    if (toAll) {
      return transportManager->sendToAll(frame);
    }

    return transportManager->send(frame, resolvedID);
  }

  bool doDispatchResponse(const CommandResponse &response,
                          uint8_t transportID) {
    if (!encoder || !transportManager) {
      LOG(LogLevel::OP_ERROR, "Communication manager not initialized");
      return false;
    }

    uint8_t resolvedID =
        (transportID == ProtocolConstants::TRANSPORT_ID_DEFAULT)
            ? lastSourceTransportID
            : transportID;
    if (resolvedID == ProtocolConstants::TRANSPORT_ID_DEFAULT) {
      resolvedID = transportManager->firstActiveID();
      if (resolvedID == ProtocolConstants::TRANSPORT_ID_DEFAULT) {
        LOG(LogLevel::OP_ERROR, "No active transport to dispatch to");
        return false;
      }
    }

    const SerializedData frame = encoder->serializeResponse(response);

    if (frame.size == 0) {
      LOG(LogLevel::OP_ERROR, "Failed to serialize response");
      return false;
    }

    return transportManager->send(frame, resolvedID);
  }

public:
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

  void onTelemetryReceived(TelemetryCallback cb, void *context = nullptr) {
    telemetryCallback = cb;
    telemetryCallbackContext = context;
  }

  void onSettingReceived(SettingCallback cb, void *context = nullptr) {
    settingCallback = cb;
    settingCallbackContext = context;
  }

  void onForwardFrame(ForwardCallback cb, void *context = nullptr) {
    forwardCallback = cb;
    forwardCallbackContext = context;
  }

  /**
   * @brief Sends a command through the default transport.
   *
   * The default is the transport the last command or response came from,
   * else the first registered one.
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

  bool dispatchTelemetry(const Telemetry &value) {
    MutexGuard guard(sendMutex);
    return doDispatchTelemetry(value, ProtocolConstants::TRANSPORT_ID_DEFAULT,
                               false);
  }

  bool dispatchTelemetry(const Telemetry &value, uint8_t transportID) {
    MutexGuard guard(sendMutex);
    return doDispatchTelemetry(value, transportID, false);
  }

  bool dispatchTelemetryToAll(const Telemetry &value) {
    MutexGuard guard(sendMutex);
    return doDispatchTelemetry(value, ProtocolConstants::TRANSPORT_ID_DEFAULT,
                               true);
  }

  bool dispatchCommandToAll(const Command &cmd) {
    MutexGuard guard(sendMutex);
    if (!encoder || !transportManager) {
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

  bool dispatchSetting(
      const SettingsData &setting,
      uint8_t transportID = ProtocolConstants::TRANSPORT_ID_DEFAULT) {
    MutexGuard guard(sendMutex);
    if (!encoder || !transportManager) {
      LOG(LogLevel::OP_ERROR, "Communication manager not initialized");
      return false;
    }

    uint8_t resolvedID =
        (transportID == ProtocolConstants::TRANSPORT_ID_DEFAULT)
            ? lastSourceTransportID
            : transportID;

    if (resolvedID == ProtocolConstants::TRANSPORT_ID_DEFAULT) {
      resolvedID = transportManager->firstActiveID();
      if (resolvedID == ProtocolConstants::TRANSPORT_ID_DEFAULT) {
        LOG(LogLevel::OP_ERROR, "No active transport to dispatch to");
        return false;
      }
    }

    const SerializedData frame = encoder->serializeSetting(setting);
    if (frame.size == 0) {
      LOG(LogLevel::OP_ERROR, "Failed to serialize setting");
      return false;
    }

    return transportManager->send(frame, resolvedID);
  }

  bool dispatchSettingToAll(const SettingsData &setting) {
    MutexGuard guard(sendMutex);
    if (!encoder || !transportManager) {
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

  bool sendResponse(uint8_t seqNum, uint16_t commandType,
                    ProtocolConstants::ResponseStatus status) {
    CommandResponse response;
    response.seqNum = seqNum;
    response.commandType = commandType;
    response.status = status;
    return sendResponse(response);
  }

  bool sendResponse(const CommandResponse &response) {
    MutexGuard guard(sendMutex);
    return doDispatchResponse(response,
                              ProtocolConstants::TRANSPORT_ID_DEFAULT);
  }

  bool sendResponse(const CommandResponse &response, uint8_t transportID) {
    MutexGuard guard(sendMutex);
    return doDispatchResponse(response, transportID);
  }

  void listen() {
    MutexGuard guard(listenMutex);

    if (!encoder || !transportManager) {
      LOG(LogLevel::OP_ERROR, "Communication manager not initialized");
      return;
    }

    transportManager->listen();
  }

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
      lastSourceTransportID = packed.sourceTransportID;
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
      lastSourceTransportID = queued.sourceTransportID;
      responseCallback(queued.response, queued.sourceTransportID,
                       responseCallbackContext);
    }
  }

  uint8_t pendingCount() const { return queue.size(); }

  void flushQueue() { queue.clear(); }

  void flushResponseQueue() { responseQueue.clear(); }
};
