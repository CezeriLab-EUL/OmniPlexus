//
// Created by dunamis on 26/05/2026.
//

#pragma once

#include "opx/shared/constants/ProtocolConstants.h"
#include "opx/shared/core/CommunicationManager.h"
#include "opx/shared/core/Config.h"
#include "opx/shared/core/platform.h" // IWYU pragma: keep
#include "opx/shared/types/RobotData.h"
#include "opx/shared/utils/Logger.h"

/**
 * @brief Used by OpxDevice and OpxSession to hold this device's settings
 *        and answer other devices that read or change them; you don't
 *        normally create one.
 *
 * Settings are configuration values, such as a speed limit or a name, that
 * another device can read and change remotely. It keeps up to
 * `MAX_SETTINGS` of them (Config.h), each with an ID from the manifest (the
 * device's typeShift in the high byte, the setting's number in the low byte)
 * and a current value.
 *
 * Other devices read settings with GET_SETTING_<name> or GET_ALL_SETTINGS
 * commands and change them with SET_SETTING_<name> commands; the facades
 * pass those to handleCommand(), which also answers with a response when
 * the sender asks for one (the generated controllers' set functions do).
 * Your code changes them with update().
 *
 * When a received SET_SETTING_<name> command stores a value, the setting's
 * own change callback (not on AVR) and then the onAnySettingChanged()
 * callback run, after the response is sent. update() runs no callbacks. A
 * setting keeps the type it was registered with: values of another type are
 * refused.
 *
 * @par Threads
 * It has no lock. OpxDevice runs handleCommand() and the callbacks in
 * `loop()`, inside update(), like your own calls. OpxSession runs them on
 * its processing thread, while its setting functions run on your thread.
 *
 * @keywords configuration, parameter, GET_ALL_SETTINGS, change callback
 */
class SettingsManager {
public:
  /// Called by handleCommand() after a received SET_SETTING_<name> command
  /// stores a value (and after its response is sent), even if the value
  /// didn't change: in OpxDevice::update() or on OpxSession's processing
  /// thread. `settingID` is the setting, `newValue` its new value (valid
  /// only during the call), and `context` the pointer given with the
  /// callback.
  using SettingChangedCallback = void (*)(uint16_t settingID,
                                          const ValueSource &newValue,
                                          void *context);

private:
  struct SettingEntry {
    SettingsData current;
    bool active = false;

#ifndef OPX_PLATFORM_AVR
    SettingChangedCallback callback = nullptr;
    void *callbackContext = nullptr;
#endif
  };

  SettingEntry entries[MAX_SETTINGS];
  uint8_t count = 0;
  CommunicationManager *commManager;
  SettingChangedCallback globalCallback = nullptr;
  void *globalCallbackContext = nullptr;

  int16_t findIndex(uint16_t settingID) const {
    for (uint8_t i = 0; i < MAX_SETTINGS; i++) {
      if (entries[i].active && entries[i].current.settingsID == settingID) {
        return i;
      }
    }
    return -1;
  }

  // True if `value` has the type the setting at `idx` was registered with.
  // Its current value always has that type: nothing else is ever stored.
  bool hasRegisteredType(int16_t idx, const ValueSource &value) const {
    return value.getType() == entries[idx].current.getType();
  }

  void doDispatch(const SettingsData &setting, uint8_t transportID) const {
    if (!commManager)
      return;
    if (transportID == ProtocolConstants::TRANSPORT_ID_DEFAULT) {
      commManager->dispatchSetting(setting);
    } else {
      commManager->dispatchSetting(setting, transportID);
    }
  }

  // Sends the response the sender asked for (seqNum != 0) and returns
  // `status`, so each handleCommand() path can end with it.
  ProtocolConstants::ResponseStatus
  respond(const Command &cmd, uint8_t seqNum, uint8_t transportID,
          ProtocolConstants::ResponseStatus status) const {
    if (seqNum != ProtocolConstants::SEQ_NUM_FIRE_AND_FORGET && commManager) {
      CommandResponse response;
      response.seqNum = seqNum;
      response.commandType = cmd.commandType;
      response.status = status;
      commManager->sendResponse(response, transportID);
    }
    return status;
  }

  void fireCallbacks(uint16_t settingID, const ValueSource &newValue,
                     int16_t idx) {
#ifndef OPX_PLATFORM_AVR
    if (entries[idx].callback) {
      entries[idx].callback(settingID, newValue, entries[idx].callbackContext);
    }
#endif
    if (globalCallback) {
      globalCallback(settingID, newValue, globalCallbackContext);
    }
  }

public:
  /**
   * @brief Creates a manager with no settings.
   *
   * @param cm Used to send setting values; if nullptr, nothing is sent.
   */
  explicit SettingsManager(CommunicationManager *cm) : commManager(cm) {
    for (uint8_t i = 0; i < MAX_SETTINGS; i++) {
      entries[i].active = false;
#ifndef OPX_PLATFORM_AVR
      entries[i].callback = nullptr;
      entries[i].callbackContext = nullptr;
#endif
    }
  }

  /**
   * @brief Adds a setting of a type, starting at that type's zero value (0,
   *        0.0 or an empty string).
   *
   * @param settingID The setting's ID.
   * @param type Its type.
   * @return true if it was added; false, with a log, if the ID is already
   *         registered or `MAX_SETTINGS` settings are registered.
   */
  bool registerSetting(uint16_t settingID, ValueType type) {
    if (count >= MAX_SETTINGS) {
      LOG(LogLevel::OP_ERROR, "Max settings reached");
      return false;
    }

    if (findIndex(settingID) >= 0) {
      LOG(LogLevel::OP_WARNING, "Setting ID already registered");
      return false;
    }

    for (uint8_t i = 0; i < MAX_SETTINGS; i++) {
      if (!entries[i].active) {
        entries[i].active = true;
        entries[i].current.settingsID = settingID;
        entries[i].current.initDefault(
            type); // sets type and zero-initializes data
        count++;
        return true;
      }
    }
    return false;
  }

  /**
   * @brief Sends every setting's value through every transport.
   *
   * @return true if every send worked, including when no setting is
   *         registered; false if any failed or there is no
   *         CommunicationManager.
   */
  bool broadcastAll() {
    if (!commManager)
      return false;
    bool allSent = true;
    for (uint8_t i = 0; i < MAX_SETTINGS; i++) {
      if (!entries[i].active)
        continue;
      if (!commManager->dispatchSettingToAll(entries[i].current)) {
        allSent = false;
      }
    }
    return allSent;
  }

  /**
   * @brief Sends one setting's value through every transport.
   *
   * @param settingID The setting's ID.
   * @return true if every send worked; false if any failed, there is no
   *         CommunicationManager, or, with a warning, the ID isn't
   *         registered.
   */
  bool broadcastOne(uint16_t settingID) {
    if (!commManager)
      return false;
    const int16_t idx = findIndex(settingID);
    if (idx < 0) {
      LOG(LogLevel::OP_WARNING, "broadcastOne: unregistered setting");
      return false;
    }
    return commManager->dispatchSettingToAll(entries[idx].current);
  }

  /**
   * @brief Sets a setting's value from your own code.
   *
   * No change callbacks run. The value must have the type the setting was
   * registered with; otherwise nothing changes and a warning is logged.
   *
   * @param settingID The setting's ID.
   * @param value The new value.
   * @param broadcast true to also send the new value through every
   *        transport.
   * @return true if the value was stored and, with `broadcast`, every send
   *         worked; false if the ID isn't registered or the value has the
   *         wrong type (both with a warning), or if `broadcast` is set and a
   *         send failed or there is no CommunicationManager (the value is
   *         stored anyway).
   */
  bool update(uint16_t settingID, const ValueSource &value,
              bool broadcast = false) {
    const int16_t idx = findIndex(settingID);
    if (idx < 0) {
      LOG(LogLevel::OP_WARNING, "update: unregistered setting");
      return false;
    }

    if (!hasRegisteredType(idx, value)) {
      LOG(LogLevel::OP_WARNING,
          "update: value type doesn't match the setting's type");
      return false;
    }

    static_cast<ValueSource &>(entries[idx].current) = value;

    if (broadcast) {
      if (!commManager)
        return false;
      return commManager->dispatchSettingToAll(entries[idx].current);
    }

    return true;
  }

  /**
   * @brief Answers a received settings command.
   *
   * The facades call it for GET_ALL_SETTINGS and for every GET_SETTING_ and
   * SET_SETTING_ command addressed to this device:
   * - GET_ALL_SETTINGS sends every setting's value back.
   * - GET_SETTING_<name> sends that setting's value back.
   * - SET_SETTING_<name> stores the command's parameter, sends the stored
   *   value back as confirmation, sends the response (see below), then runs
   *   the change callbacks, even if the value didn't change.
   *
   * A SET_SETTING_ value whose type isn't the setting's registered type
   * (the manifest gives the command a different type) is refused with a
   * warning: nothing is stored, no value is sent back, and no callback runs.
   *
   * If the sender asked for a response (`seqNum` isn't
   * ProtocolConstants::SEQ_NUM_FIRE_AND_FORGET, as with the generated
   * controllers' set functions), it gets one with the returned status, for
   * refused commands too. That resolves its pending ACK.
   *
   * @param cmd The command.
   * @param transportID The transport it came from; answers are sent there
   *        (ProtocolConstants::TRANSPORT_ID_DEFAULT: the default transport).
   * @param seqNum The command's `seqNum`; 0 (the default) sends no response.
   * @return What happened, also sent as the response:
   *         - ResponseStatus::OK: a set command's value was stored, or a get
   *           command's value(s) were sent back.
   *         - ResponseStatus::INVALID_PARAMS: a set command's value has the
   *           wrong type (with a warning).
   *         - ResponseStatus::UNKNOWN_COMMAND_TYPE: the setting isn't
   *           registered, or it isn't a settings command (with a warning).
   */
  ProtocolConstants::ResponseStatus
  handleCommand(const Command &cmd, uint8_t transportID,
                uint8_t seqNum = ProtocolConstants::SEQ_NUM_FIRE_AND_FORGET) {
    using ProtocolConstants::ResponseStatus;
    const uint16_t cmdType = cmd.commandType;

    if (cmdType == ProtocolConstants::GET_ALL_SETTINGS_COMMAND) {
      for (uint8_t i = 0; i < MAX_SETTINGS; i++) {
        if (!entries[i].active)
          continue;
        doDispatch(entries[i].current, transportID);
      }
      return respond(cmd, seqNum, transportID, ResponseStatus::OK);
    }

    const uint8_t localID = cmdType & 0xFF;
    const uint8_t category = (cmdType >> 8) & 0x07;
    const uint8_t typeShift = (cmdType >> 11) & 0x1F;

    const bool isSettingGet = (category == 0x2);
    const bool isSettingSet = (category == 0x3);

    if (!isSettingGet && !isSettingSet) {
      LOG(LogLevel::OP_WARNING, "handleCommand: invalid command type");
      return respond(cmd, seqNum, transportID,
                     ResponseStatus::UNKNOWN_COMMAND_TYPE);
    }

    const uint16_t settingID =
        static_cast<uint16_t>((typeShift << 8) | localID);

    const int16_t idx = findIndex(settingID);
    if (idx < 0) {
      LOG(LogLevel::OP_WARNING, "handleCommand: unregistered setting ID");
      return respond(cmd, seqNum, transportID,
                     ResponseStatus::UNKNOWN_COMMAND_TYPE);
    }

    if (isSettingGet) {
      doDispatch(entries[idx].current, transportID);
      return respond(cmd, seqNum, transportID, ResponseStatus::OK);
    }

    if (!hasRegisteredType(idx, cmd.params[0])) {
      LOG(LogLevel::OP_WARNING,
          "handleCommand: value type doesn't match the setting's type");
      return respond(cmd, seqNum, transportID, ResponseStatus::INVALID_PARAMS);
    }

    static_cast<ValueSource &>(entries[idx].current) = cmd.params[0];
    doDispatch(entries[idx].current, transportID);
    respond(cmd, seqNum, transportID, ResponseStatus::OK);
    fireCallbacks(settingID, entries[idx].current, idx);
    return ResponseStatus::OK;
  }

  /**
   * @brief Returns a setting's current value.
   *
   * @param settingID The setting's ID.
   * @return The setting, or nullptr if the ID isn't registered. It points
   *         into the manager and changes with update() and received
   *         commands.
   */
  const SettingsData *get(uint16_t settingID) const {
    const int16_t idx = findIndex(settingID);
    if (idx < 0)
      return nullptr;
    return &entries[idx].current;
  }

#ifndef OPX_PLATFORM_AVR
  /**
   * @brief Sets the function run when a received SET_SETTING_<name> command
   *        stores this setting.
   *
   * Not available on AVR boards; use onAnySettingChanged() there.
   *
   * @param settingID The setting's ID.
   * @param cb The function, or nullptr; replaces any previous one.
   * @param context Pointer passed back to `cb` on every call.
   * @return true if the setting is registered; false, with a warning,
   *         otherwise.
   */
  bool attachCallback(uint16_t settingID, SettingChangedCallback cb,
                      void *context = nullptr) {
    const int16_t idx = findIndex(settingID);
    if (idx < 0) {
      LOG(LogLevel::OP_WARNING, "attachCallback: unregistered setting");
      return false;
    }
    entries[idx].callback = cb;
    entries[idx].callbackContext = context;
    return true;
  }
#endif
  /**
   * @brief Sets the function run when a received SET_SETTING_<name> command
   *        stores any setting.
   *
   * It runs after that setting's own callback.
   *
   * @param cb The function, or nullptr; replaces any previous one.
   * @param context Pointer passed back to `cb` on every call.
   */
  void onAnySettingChanged(SettingChangedCallback cb, void *context = nullptr) {
    globalCallback = cb;
    globalCallbackContext = context;
  }

  /**
   * @brief Returns how many settings are registered.
   *
   * @return From 0 to `MAX_SETTINGS`.
   */
  uint8_t registeredCount() const { return count; }
};
