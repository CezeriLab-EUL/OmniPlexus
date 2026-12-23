//
// OmniPlexus (opx) - Embedded Device Facade
//

#pragma once

#include "opx/shared/core/Config.h" // IWYU pragma: keep

#ifdef OPX_FRAMEWORK_ARDUINO
#include "opx/shared/core/CommunicationManager.h"
#include "opx/shared/core/DeviceRegistry.h"
#include "opx/shared/core/PlatformClock.h"
#include "opx/shared/core/SettingsManager.h"
#include "opx/shared/core/TelemetryManager.h"
#include "opx/shared/core/TransportManager.h"
#include "opx/shared/core/TriggerConfig.h"
#include "opx/shared/core/platform.h"
#include "opx/shared/interfaces/IConnectable.h"
#include "opx/shared/interfaces/IPlatformClock.h"
#include "opx/shared/interfaces/ITransport.h"
#include "opx/shared/protocol/BinaryEncoder.h"
#include "opx/shared/types/ProtocolTypes.h"
#include "opx/shared/utils/Logger.h"

#if OPX_TARGET_ESP32
#include "opx/embedded/transport/http/EspHttpTransport.h"
#include "opx/embedded/transport/tcp/EspTcpTransport.h"
#include "opx/shared/mutex/FreeRtosMutex.h"
#endif

#include "opx/embedded/transport/serial/ArduinoSerialTransport.h"
#include "opx/shared/mutex/NullMutex.h"

#if OPX_CDNC_MASTER
#include "opx/embedded/transport/cdnc/CDnC.h"
#include "opx/embedded/transport/cdnc/CDnCManager.h"
#include "opx/embedded/transport/cdnc/CDnCTransport.h"
#endif

#if OPX_CDNC_SLAVE
#include "opx/embedded/transport/cdnc/CDnCSlaveManager.h"
#include "opx/embedded/transport/cdnc/CDnCSlaveTransport.h"
#endif

enum class OpxDeviceTransportCategory : uint8_t {
  OPX_SERIAL = 0,
  OPX_TCP = 1,
  OPX_HTTP = 2
};

// OPX_TRANSPORT_ID_STRIDE = instance slots reserved per category.
// NOT the same as MAX_TRANSPORTS (Config.h) — that caps how many
// transports can be simultaneously registered; this just sizes the ID
// address space per category so instances don't collide across categories.

static constexpr uint8_t OPX_TRANSPORT_ID_BASE = 0x30;
static constexpr uint8_t OPX_TRANSPORT_ID_STRIDE = 8;

constexpr uint8_t opxComposeTransportID(OpxDeviceTransportCategory category,
                                        uint8_t instance) {
  return OPX_TRANSPORT_ID_BASE +
         static_cast<uint8_t>(category) * OPX_TRANSPORT_ID_STRIDE + instance;
}

class OpxDevice {
public:
  // ── Handler type aliases ───────────────────────────────────────────────────
  using CommandHandler = void (*)(const Command &, const uint8_t &,
                                  uint8_t sourceTransportID, void *context);
  using ResponseHandler = void (*)(const CommandResponse &,
                                   uint8_t sourceTransportID, void *context);
  using TelemetryHandler = void (*)(const Telemetry &,
                                    uint8_t sourceTransportID, void *context);
  using SettingHandler = void (*)(const SettingsData &,
                                  uint8_t sourceTransportID, void *context);
  using ConnectionLostHandler = void (*)();

  // ── Construction / Destruction ─────────────────────────────────────────────
  /**
   * @brief Creates a device with no transports.
   *
   * Fails to link if this file was built with different Config.h values from
   * OmniPlexus itself; see "Detecting a mismatch" in Config.h.
   */
  OpxDevice() {
    // Inline, so it is compiled with the caller's Config.h values.
    OPX_CONFIG_CHECK();
    construct();
  }
  /**
   * @brief Closes every transport and stops the listen task, as endAll()
   *        does.
   *
   * Don't delete the device from one of its own callbacks. OmniPlexus keeps
   * using the freed memory afterwards (the listen task, or the update() call
   * that ran the callback), and the program crashes. It logs an error first.
   */
  ~OpxDevice();
  OpxDevice(const OpxDevice &) = delete;
  OpxDevice &operator=(const OpxDevice &) = delete;

  // ── Transport Setup ────────────────────────────────────────────────────────
  template <typename SerialType>
  bool beginSerial(SerialType &serial, uint32_t baud, uint8_t instance = 0);

#if OPX_TARGET_ESP32
  bool beginTcpServer(uint16_t port, uint8_t instance = 0,
                      uint32_t stackSize = 4096);
  bool beginHttpServer(uint16_t port, uint8_t instance = 0,
                       uint32_t stackSize = 4096);
  bool beginHttpClient(const char *host, uint16_t port, uint8_t instance = 0);
  bool beginTcpClient(const char *host, uint16_t port,
                      uint8_t maxReconnectAttempts = 5,
                      uint32_t reconnectDelayMs = 2000, uint8_t instance = 0,
                      uint32_t stackSize = 4096);
#endif

  bool addRawTransport(ITransport *transport, uint8_t id);

  // ── Transport Teardown ─────────────────────────────────────────────────────
  /**
   * @brief Closes and deletes the transport of a category and instance.
   *
   * It waits until the listen task and any send have stopped using the
   * transport, so it is safe to call from `loop()` while they run. On ESP32,
   * closing the last transport also stops the listen task.
   *
   * Don't call it from the onTelemetry() or onSetting() handler: those run
   * while OmniPlexus is listening (on ESP32 on the listen task, on other
   * boards inside update()). There it does nothing and logs an error. The
   * other handlers (commands, responses, connection and device events) run
   * after listening, so calling it from them is fine.
   *
   * @param category The kind of transport.
   * @param instance Which transport of that kind.
   */
  void end(OpxDeviceTransportCategory category, uint8_t instance = 0);
  /**
   * @brief Closes and deletes every transport, and stops the listen task.
   *
   * Don't call it from an OmniPlexus callback. It does nothing and logs an
   * error when called from:
   * - the onTelemetry() or onSetting() handler: on ESP32 it would wait
   *   forever for the listen task to stop, and elsewhere it would delete a
   *   transport that is still in use;
   * - the onCommand() or onResponse() handler, the onDiscover(),
   *   onAnnounce(), onHeartbeat() or onHeartbeatAck() hook, the
   *   onDeviceConnected() callback, or a setting callback
   *   (attachSettingCallback(), onAnySettingChanged()) run by a received
   *   command: update() is still using what it would delete.
   *
   * Instead, set a flag in the callback and call endAll() from `loop()`.
   */
  void endAll();

  // ── Main Loop
  // ───────────────────────────────────────────────────────────────
  void update();

  // ── Sending
  // ─────────────────────────────────────────────────────────────────
  bool
  sendCommand(const Command &cmd,
              uint8_t transportID = ProtocolConstants::TRANSPORT_ID_DEFAULT);
  bool sendResponse(const CommandResponse &response);
  bool sendResponse(uint8_t seqNum, uint16_t commandType,
                    ProtocolConstants::ResponseStatus status);
  bool sendTelemetry(const Telemetry &telemetry);

  // ── Event Handlers
  // ──────────────────────────────────────────────────────────
  void onCommand(CommandHandler handler, void *context = nullptr);
  void onResponse(ResponseHandler handler, void *context = nullptr);
  void onTelemetry(TelemetryHandler handler, void *context = nullptr);
  void onSetting(SettingHandler handler, void *context = nullptr);
  void onConnectionLost(ConnectionLostHandler callback);

  // ── Discovery
  // ────────────────────────────────────────────────────────────────
  void setTypeShift(uint8_t typeShift);
  void announce();
  void discover();
  void onDeviceConnected(DeviceRegistry::DeviceConnectedCallback cb,
                         void *context = nullptr);
  void onDeviceDisconnected(DeviceRegistry::DeviceDisconnectedCallback cb,
                            void *context = nullptr);
  bool isDeviceConnected(uint8_t typeShift) const;
  /**
   * @brief Returns the transport a connected device was last announced on.
   *
   * @param typeShift The device's type number.
   * @return The transport ID, or ProtocolConstants::TRANSPORT_ID_NONE if the
   *         device isn't connected. No transport has that ID, so a send to it
   *         fails.
   */
  uint8_t transportIDFor(uint8_t typeShift) const;

  // ── Protocol-level command hooks ──────────────────────────────────────────
  // Called AFTER the library's own default handling for each protocol command.
  // Use on bridge nodes (e.g. STM32 routing CDnC ↔ Serial) to intercept
  // DISCOVER/ANNOUNCE/HEARTBEAT without blocking the library's protocol logic.
  using ProtocolCommandHook = void (*)(const Command &, uint8_t srcTransportID,
                                       void *ctx);

  void onDiscover(ProtocolCommandHook hook, void *ctx = nullptr);
  void onAnnounce(ProtocolCommandHook hook, void *ctx = nullptr);
  void onHeartbeat(ProtocolCommandHook hook, void *ctx = nullptr);
  void onHeartbeatAck(ProtocolCommandHook hook, void *ctx = nullptr);

  // ── Heartbeat
  // ────────────────────────────────────────────────────────────────
  void setHeartbeatTimeout(uint32_t timeoutMs);
  void setPeerHeartbeatInterval(uint32_t intervalMs);
  void setAnnounceInterval(uint32_t intervalMs);

  // ── Telemetry management ──────────────────────────────────────────────────
  bool registerTelemetry(uint16_t sourceID, TriggerConfig trigger);
  bool updateTelemetry(uint16_t sourceID, const ValueSource &value);
  bool sendTelemetryNow(uint16_t sourceID);
  bool setTelemetryTrigger(uint16_t sourceID, TriggerConfig trigger);
  bool enableTelemetry(uint16_t sourceID);
  bool disableTelemetry(uint16_t sourceID);
  bool unregisterTelemetry(uint16_t sourceID);

  // ── Settings management ───────────────────────────────────────────────────
  bool registerSetting(uint16_t settingID, ValueType type);
  bool updateSetting(uint16_t settingID, const ValueSource &value,
                     bool broadcast = false);
  bool attachSettingCallback(uint16_t settingID,
                             SettingsManager::SettingChangedCallback cb,
                             void *context = nullptr);
  void onAnySettingChanged(SettingsManager::SettingChangedCallback cb,
                           void *context = nullptr);
  /**
   * @brief Sends every registered setting's value through every transport.
   *
   * @return true if every send worked, including when no setting is
   *         registered; false if any failed.
   */
  bool broadcastAllSettings();
  /**
   * @brief Sends one setting's value through every transport.
   *
   * @param settingID The setting's ID.
   * @return true if every send worked; false if any failed or the setting
   *         isn't registered.
   */
  bool broadcastOneSetting(uint16_t settingID);
  const SettingsData *getSetting(uint16_t settingID) const;

  // ── Forwarding
  // ───────────────────────────────────────────────────────────────
  bool forwardBetween(uint8_t transportA, uint8_t transportB);

#if OPX_CDNC_MASTER
  // ── CDnC master
  // ──────────────────────────────────────────────────────────────
  using CdncSlaveCallback = void (*)(uint8_t slaveIndex, void *context);
  void onCdncSlaveConnected(CdncSlaveCallback cb, void *context = nullptr);
  void onCdncSlaveDisconnected(CdncSlaveCallback cb, void *context = nullptr);

  bool beginCDnC();
  uint16_t exchangeCDnC();
  void endCDnC();

  bool cdncSlaveAlive(uint8_t slave);
  uint16_t cdncAliveMask();
  cdnc_slave_state_t cdncSlaveState(uint8_t slave);

  bool cdncSend(uint8_t slave, uint8_t byte);
  bool cdncRecv(uint8_t slave, uint8_t *out);
  uint8_t cdncAvailable(uint8_t slave);
#endif

#if OPX_CDNC_SLAVE
  // ── CDnC slave
  // ───────────────────────────────────────────────────────────────
  bool beginCDnC(uint8_t dataPin, uint8_t clkPin);
  void endCDnCSlave();
#endif

  // ── Escape hatch
  // ─────────────────────────────────────────────────────────────
  CommunicationManager *comms();
  TransportManager *transportManager() { return &tm; }

  // ── Device Access ────────────────────────────────────────────────────────
  // Unlike OpxSession::getDevice<T>(), this returns a fresh, cheap-to-construct
  // value each call rather than a cached reference — generated Controller
  // classes are stateless wrappers around CommunicationManager&, so there's
  // nothing worth caching, and avoiding a heap-backed cache keeps this safe
  // on constrained targets (AVR, etc.).
  template <typename TController> TController getDevice() {
    return TController(*comms());
  }

private:
  // ── Nested types
  // ─────────────────────────────────────────────────────────────
  struct TransportSlot {
    ITransport *transport = nullptr;
    IConnectable *connectable = nullptr;
    uint8_t id = 0;
    bool active = false;
  };

  struct ForwardingPair {
    uint8_t transportA = 0;
    uint8_t transportB = 0;
    bool active = false;
  };

  // ── Core protocol state
  // ───────────────────────────────────────────────────────
  BinaryEncoder encoder;
  PlatformClock clock;
  TransportManager tm;
  DeviceRegistry deviceRegistry;
  uint8_t ownTypeShift = 0xFF;

#if OPX_TARGET_ESP32
  FreeRtosMutex sendMutex;
  FreeRtosMutex listenMutex;
#else
  NullMutex sendMutex;
  NullMutex listenMutex;
#endif

  // Lazily created on first use so unused features (telemetry, settings) cost
  // nothing on constrained targets.
  CommunicationManager *cm = nullptr;
  TelemetryManager *telemetryManager = nullptr;
  SettingsManager *settingsManager = nullptr;

  void ensureCommunicationManager();
  void ensureTelemetryManager();
  void ensureSettingsManager();
  void rewireHandlers();

  // ── Transport slots
  // ───────────────────────────────────────────────────────────
  TransportSlot slots[MAX_TRANSPORTS];
  uint8_t activeSlotCount = 0;

  TransportSlot *findSlot(uint8_t id);
  bool slotOccupied(uint8_t id) const;
  bool hasAnyConnectedPeer() const;
  bool addTransport(ITransport *transport, uint8_t id,
                    IConnectable *connectable = nullptr);
  void removeTransport(uint8_t id);

  // ── Forwarding
  // ───────────────────────────────────────────────────────────────
  ForwardingPair forwardingPairs[MAX_FORWARDING_PAIRS];
  void handleForwarding(const TaggedFrame &frame);
  static uint8_t extractTypeShift(const RawData &frame);
  static void forwardBridge(const TaggedFrame &frame, void *context);

  // ── Heartbeat state
  // ───────────────────────────────────────────────────────────
  uint32_t heartbeatTimeoutMs = 3000;
  uint32_t lastHeartbeatMs = 0;
  bool heartbeatReceived = false;
  bool connectionLost = false;
  // this device sending heartbeats to its own peers
  uint32_t peerHeartbeatIntervalMs = 1000;
  uint32_t lastPeerHeartbeatSentMs = 0;
  // Periodic re-announce: self-heals a missed/lost initial announce.
  // Deliberately much longer than peerHeartbeatIntervalMs — announce is
  // heavier and doesn't need heartbeat-frequency repetition.
  uint32_t announceIntervalMs = 15000;
  uint32_t lastAnnounceSentMs = 0;

  // ── User callbacks
  // ────────────────────────────────────────────────────────────
  CommandHandler commandHandler = nullptr;
  void *commandHandlerContext = nullptr;
  ResponseHandler responseHandler = nullptr;
  void *responseHandlerContext = nullptr;
  TelemetryHandler telemetryHandler = nullptr;
  void *telemetryHandlerContext = nullptr;
  SettingHandler settingHandler = nullptr;
  void *settingHandlerContext = nullptr;
  ConnectionLostHandler connectionLostCallback = nullptr;

  // Protocol-level command hooks
  ProtocolCommandHook discoverHook = nullptr;
  void *discoverHookContext = nullptr;
  ProtocolCommandHook announceHook = nullptr;
  void *announceHookContext = nullptr;
  ProtocolCommandHook heartbeatHook = nullptr;
  void *heartbeatHookContext = nullptr;
  ProtocolCommandHook heartbeatAckHook = nullptr;
  void *heartbeatAckHookContext = nullptr;

  // ── Static protocol bridges (CommunicationManager callbacks) ──────────────
  static void commandBridge(const Command &cmd, const uint8_t &seqNum,
                            uint8_t sourceTransportID, void *context);
  static void responseBridge(const CommandResponse &response,
                             uint8_t sourceTransportID, void *context);
  static void telemetryBridge(const Telemetry &telemetry,
                              uint8_t sourceTransportID, void *context);
  static void settingBridge(const SettingsData &setting,
                            uint8_t sourceTransportID, void *context);

#if OPX_TARGET_ESP32
  // ── ESP32 listen task
  // ─────────────────────────────────────────────────────────
  TaskHandle_t listenTaskHandle = nullptr;
  volatile bool listenTaskShouldStop = false;
  SemaphoreHandle_t listenTaskDoneSem = nullptr;
  friend void opxListenTask(void *param);
  void ensureListenTaskStarted(uint32_t stackSize = 4096);
  void ensureListenedTo();
  void stopListenTask();
#endif

  // ── Listen-path detection
  // ─────────────────────────────────────────────────────
  // Set while update() itself runs cm->listen() (no listen task), so
  // calledFromListen() also spots callbacks that listen runs on the loop task.
#if OPX_TARGET_ESP32
  TaskHandle_t updateListenTask = nullptr;
#else
  bool listeningInUpdate = false;
#endif
  // True if the caller is running inside cm->listen(): on the listen task,
  // or in a callback of the listen that update() runs. listenMutex is held
  // there and isn't recursive.
  bool calledFromListen() const;
  // Set while update() runs cm->processCommands() and processResponses(),
  // whose handlers endAll() must not run from (it deletes cm).
  bool processingInUpdate = false;
  // True if the caller is a handler run by update()'s command or response
  // processing.
  bool calledFromProcessing() const;

  // The constructor's work, compiled with OmniPlexus's own values.
  void construct();

#if OPX_CDNC_MASTER
  // ── CDnC master state
  // ─────────────────────────────────────────────────────────
  CDnCManager *cdncManager = nullptr;
  bool cdncActive = false;
  uint16_t _cdncPrevAliveMask = 0;

  CdncSlaveCallback _cdncSlaveConnectedCb = nullptr;
  void *_cdncSlaveConnectedCtx = nullptr;
  CdncSlaveCallback _cdncSlaveDisconnectedCb = nullptr;
  void *_cdncSlaveDisconnectedCtx = nullptr;
#endif

#if OPX_CDNC_SLAVE
  // ── CDnC slave state
  // ──────────────────────────────────────────────────────────
  CDnCSlaveManager *_cdncSlaveManager = nullptr;
  bool _cdncSlaveActive = false;
#endif
};

// ── beginSerial() template definition ────────────────────────────────────────
template <typename SerialType>
bool OpxDevice::beginSerial(SerialType &serial, uint32_t baud,
                            uint8_t instance) {
  const uint8_t id =
      opxComposeTransportID(OpxDeviceTransportCategory::OPX_SERIAL, instance);
  if (slotOccupied(id)) {
    LOG(LogLevel::OP_WARNING, "OpxDevice: SERIAL slot already occupied. Call "
                              "end(SERIAL, instance) first.");
    return false;
  }
  auto *transport = new ArduinoSerialTransport<SerialType>(serial, baud);
  transport->begin();
  return addTransport(transport, id);
}

// ── Protocol hook setters (inline — see note below) ──────────────────────────
// These, and the CDnC blocks that follow, must live in the header so the
// sketch's #define OPX_CDNC_MASTER / OPX_CDNC_SLAVE is visible at compile
// time. The Arduino build system compiles library .cpp files separately and
// does not see defines from the sketch.
inline void OpxDevice::onDiscover(ProtocolCommandHook h, void *c) {
  discoverHook = h;
  discoverHookContext = c;
}
inline void OpxDevice::onAnnounce(ProtocolCommandHook h, void *c) {
  announceHook = h;
  announceHookContext = c;
}
inline void OpxDevice::onHeartbeat(ProtocolCommandHook h, void *c) {
  heartbeatHook = h;
  heartbeatHookContext = c;
}
inline void OpxDevice::onHeartbeatAck(ProtocolCommandHook h, void *c) {
  heartbeatAckHook = h;
  heartbeatAckHookContext = c;
}

// ── OPX_CDNC_MASTER inline definitions ───────────────────────────────────────
#if OPX_CDNC_MASTER

inline bool OpxDevice::beginCDnC() {
  if (cdncActive) {
    LOG(LogLevel::OP_WARNING, "OpxDevice: CDnC already active.");
    return false;
  }
  ensureCommunicationManager();
  cdnc_init();
  cdncManager = new CDnCManager();
  if (!cdncManager->init(&tm)) {
    LOG(LogLevel::OP_ERROR, "OpxDevice: CDnCManager failed to initialize.");
    delete cdncManager;
    cdncManager = nullptr;
    return false;
  }
  _cdncPrevAliveMask = 0;
  cdncActive = true;
  return true;
}

inline void OpxDevice::endCDnC() {
  if (!cdncActive)
    return;
  for (uint8_t i = 0; i < CDNC_MAX_SLAVES; i++)
    tm.remove(i);
  tm.remove(CDNC_TRANSPORT_ID_BROADCAST);
  delete cdncManager;
  cdncManager = nullptr;
  cdncActive = false;
}

inline uint16_t OpxDevice::exchangeCDnC() {
  if (!cdncActive)
    return 0;
  uint16_t valid = cdnc_exchange();
  delayMicroseconds(CDNC_GAP_US);
  uint16_t aliveMask = cdnc_alive_mask();
  uint16_t changed = aliveMask ^ _cdncPrevAliveMask;
  if (changed) {
    for (uint8_t s = 0; s < CDNC_MAX_SLAVES; s++) {
      if (!((changed >> s) & 1))
        continue;
      bool nowAlive = (aliveMask >> s) & 1;
      if (nowAlive) {
        if (_cdncSlaveConnectedCb)
          _cdncSlaveConnectedCb(s, _cdncSlaveConnectedCtx);
      } else {
        if (_cdncSlaveDisconnectedCb)
          _cdncSlaveDisconnectedCb(s, _cdncSlaveDisconnectedCtx);
        deviceRegistry.removeByTransport(s);
      }
    }
    _cdncPrevAliveMask = aliveMask;
  }
  return valid;
}

inline bool OpxDevice::cdncSlaveAlive(uint8_t s) { return cdnc_slave_alive(s); }
inline uint16_t OpxDevice::cdncAliveMask() { return cdnc_alive_mask(); }
inline cdnc_slave_state_t OpxDevice::cdncSlaveState(uint8_t s) {
  return cdnc_slave_state_get(s);
}
inline bool OpxDevice::cdncSend(uint8_t s, uint8_t b) {
  return cdnc_send_byte(s, b);
}
inline bool OpxDevice::cdncRecv(uint8_t s, uint8_t *o) {
  return cdnc_recv_byte(s, o);
}
inline uint8_t OpxDevice::cdncAvailable(uint8_t s) {
  return cdnc_rx_available(s);
}

inline void OpxDevice::onCdncSlaveConnected(CdncSlaveCallback cb, void *ctx) {
  _cdncSlaveConnectedCb = cb;
  _cdncSlaveConnectedCtx = ctx;
}
inline void OpxDevice::onCdncSlaveDisconnected(CdncSlaveCallback cb,
                                               void *ctx) {
  _cdncSlaveDisconnectedCb = cb;
  _cdncSlaveDisconnectedCtx = ctx;
}

#endif // OPX_CDNC_MASTER

// ── OPX_CDNC_SLAVE inline definitions ────────────────────────────────────────
#if OPX_CDNC_SLAVE

inline bool OpxDevice::beginCDnC(uint8_t dataPin, uint8_t clkPin) {
  if (_cdncSlaveActive) {
    LOG(LogLevel::OP_WARNING, "OpxDevice: CDnC slave already active.");
    return false;
  }
  ensureCommunicationManager();
  _cdncSlaveManager = new CDnCSlaveManager(dataPin, clkPin);
  if (!_cdncSlaveManager->init(&tm)) {
    LOG(LogLevel::OP_ERROR,
        "OpxDevice: CDnCSlaveManager failed to initialize.");
    delete _cdncSlaveManager;
    _cdncSlaveManager = nullptr;
    return false;
  }
  _cdncSlaveActive = true;
  return true;
}

inline void OpxDevice::endCDnCSlave() {
  if (!_cdncSlaveActive)
    return;
  tm.remove(CDNC_SLAVE_TRANSPORT_ID);
  delete _cdncSlaveManager;
  _cdncSlaveManager = nullptr;
  _cdncSlaveActive = false;
}

#endif // OPX_CDNC_SLAVE

#endif // OPX_FRAMEWORK_ARDUINO
