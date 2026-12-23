//
// Created by dunamis on 27/05/2026.
//

#pragma once

#include "opx/shared/constants/ProtocolConstants.h"
#include "opx/shared/core/Config.h"
#include "opx/shared/core/platform.h" // IWYU pragma: keep
#include "opx/shared/interfaces/IPlatformClock.h"
#include "opx/shared/utils/Logger.h"

/**
 * @brief Used by OpxDevice and OpxSession to track which other devices
 *        (peers) are connected; you don't normally create one.
 *
 * A device counts as connected once it has announced itself: the facades
 * call handleAnnounce() for each ANNOUNCE command they receive, for example
 * in reply to discovery. Each device is identified by its typeShift, the
 * device-type number from its manifest (0 to 31, the top five bits of its
 * command types), and the registry remembers the transport its last
 * announcement came from. It holds up to `MAX_DISCOVERED_DEVICES` devices
 * (Config.h).
 *
 * With a clock set, a connected device that isn't heard from for the device
 * timeout (5000 ms unless setDeviceTimeout() changes it) is removed by
 * checkTimeouts() as disconnected. "Heard from" means an announcement or a
 * heartbeat, which the facades pass to handleAnnounce() and markAlive().
 * Without a clock, devices never time out.
 *
 * @par Threads
 * It has no lock. OpxDevice uses it from `loop()`: update() runs
 * checkTimeouts(), and the commands it processes call handleAnnounce() and
 * markAlive(). OpxSession calls those on its processing thread, while
 * isConnected(), transportIDFor(), the callback setters and disconnect()
 * (removeByTransport()) run on your thread. OpxDevice::end() and endAll()
 * call removeByTransport() and clear() from where you call them.
 *
 * @keywords discovery, announce, heartbeat, peer, timeout
 */
class DeviceRegistry {
public:
  /// Called by handleAnnounce() when a device is added, on the thread that
  /// runs it (OpxDevice: `loop()`, inside update(); OpxSession: the
  /// processing thread). `typeShift` is the device's type number,
  /// `transportID` the transport its announcement came from, and `context`
  /// the pointer given to onDeviceConnected().
  using DeviceConnectedCallback = void (*)(uint8_t typeShift,
                                           uint8_t transportID, void *context);
  /// Called when a device is removed: by checkTimeouts() when it timed out,
  /// or by handleDisconnect(), removeByTransport() or clear(), on the thread
  /// that calls them. `typeShift` is the device's type number, `transportID`
  /// the transport it was last announced on, and `context` the pointer given
  /// to onDeviceDisconnected().
  using DeviceDisconnectedCallback = void (*)(uint8_t typeShift,
                                              uint8_t transportID,
                                              void *context);

private:
  struct DeviceEntry {
    uint8_t typeShift = 0;
    uint8_t transportID = 0;
    uint32_t lastSeenMs = 0;
    // True once lastSeenMs holds a real clock reading. Kept separate because
    // the clock can legitimately read 0 (at boot or after rollover).
    bool seen = false;
    bool active = false;
  };

  DeviceEntry entries[MAX_DISCOVERED_DEVICES];
  uint8_t count = 0;

  DeviceConnectedCallback connectedCallback = nullptr;
  DeviceDisconnectedCallback disconnectedCallback = nullptr;
  void *connectedCallbackContext = nullptr;
  void *disconnectedCallbackContext = nullptr;

  IPlatformClock *clock = nullptr;
  uint32_t deviceTimeoutMs = 5000;

  int16_t findIndex(uint8_t typeShift) const {
    for (uint8_t i = 0; i < MAX_DISCOVERED_DEVICES; i++) {
      if (entries[i].active && entries[i].typeShift == typeShift) {
        return i;
      }
    }
    return -1;
  }

public:
  /**
   * @brief Creates an empty registry.
   *
   * @param clock Clock used to time devices out, or nullptr; without one,
   *        devices never time out (see setClock()).
   */
  DeviceRegistry(IPlatformClock *clock = nullptr) : clock(clock) {
    for (uint8_t i = 0; i < MAX_DISCOVERED_DEVICES; i++) {
      entries[i].active = false;
    }
  }

  /**
   * @brief Sets the clock used to time devices out.
   *
   * A device added while there was no clock isn't timed out until it is
   * heard from again with one.
   *
   * @param c The clock, or nullptr to stop timing devices out.
   */
  void setClock(IPlatformClock *c) { clock = c; }
  /**
   * @brief Sets how long a connected device may stay silent before
   *        checkTimeouts() removes it.
   *
   * It applies to devices already connected too.
   *
   * @param timeoutMs Time in milliseconds; the default is 5000.
   */
  void setDeviceTimeout(uint32_t timeoutMs) { deviceTimeoutMs = timeoutMs; }
  /**
   * @brief Records that a connected device was just heard from, which
   *        restarts its timeout.
   *
   * Does nothing for a device that isn't connected (it must announce first)
   * or when there is no clock.
   *
   * @param typeShift The device's type number.
   */
  void markAlive(uint8_t typeShift) {
    if (!clock)
      return;
    const int16_t idx = findIndex(typeShift);
    if (idx < 0)
      return;
    entries[idx].lastSeenMs = clock->millis();
    entries[idx].seen = true;
  }

  /**
   * @brief Adds a device that announced itself, or refreshes one already
   *        connected.
   *
   * A new device is added with the transport the announcement came from,
   * and the connected callback runs. For a device already connected, it
   * takes the new transport and restarts the timeout, without a callback.
   * When `MAX_DISCOVERED_DEVICES` devices are connected, a new one isn't
   * added and an error is logged.
   *
   * @param typeShift The device's type number.
   * @param transportID The transport the announcement came from.
   */
  void handleAnnounce(uint8_t typeShift, uint8_t transportID) {
    const int16_t idx = findIndex(typeShift);

    if (idx >= 0) {
      entries[idx].transportID = transportID;
      // Update lastSeenMs on re-announce
      if (clock) {
        entries[idx].lastSeenMs = clock->millis();
        entries[idx].seen = true;
      }
      return;
    }

    if (count >= MAX_DISCOVERED_DEVICES) {
      LOG(LogLevel::OP_ERROR, "DeviceRegistry: Max device limit reached. "
                              "Cannot register new device.");
      return;
    }

    for (uint8_t i = 0; i < MAX_DISCOVERED_DEVICES; i++) {
      if (!entries[i].active) {
        entries[i].active = true;
        entries[i].typeShift = typeShift;
        entries[i].transportID = transportID;
        entries[i].lastSeenMs = clock ? clock->millis() : 0;
        entries[i].seen = clock != nullptr;
        count++;
        if (connectedCallback) {
          connectedCallback(typeShift, transportID, connectedCallbackContext);
        }
        return;
      }
    }
  }

  /**
   * @brief Removes a device and runs the disconnected callback.
   *
   * Logs a warning if the device isn't connected. The facades don't call it
   * today; devices leave through checkTimeouts(), removeByTransport() and
   * clear().
   *
   * @param typeShift The device's type number.
   */
  void handleDisconnect(uint8_t typeShift) {
    const int16_t idx = findIndex(typeShift);
    if (idx < 0) {
      LOG(LogLevel::OP_WARNING,
          "DeviceRegistry: Received disconnect for unknown device");
      return;
    }

    const uint8_t transportID = entries[idx].transportID;
    entries[idx].active = false;
    entries[idx].transportID = 0;
    entries[idx].typeShift = 0;
    count--;
    if (disconnectedCallback) {
      disconnectedCallback(typeShift, transportID, disconnectedCallbackContext);
    }
  }

  /**
   * @brief Removes every connected device that wasn't heard from within the
   *        device timeout, running the disconnected callback for each.
   *
   * Call it regularly (OpxDevice::update() and OpxSession's processing
   * thread do). It does nothing without a clock, skips devices that haven't
   * been heard from since a clock was set, and keeps working when the clock
   * wraps around.
   */
  void checkTimeouts() {
    if (!clock)
      return;
    const uint32_t now = clock->millis();
    for (uint8_t i = 0; i < MAX_DISCOVERED_DEVICES; i++) {
      if (!entries[i].active)
        continue;
      if (!entries[i].seen)
        continue; // never seen yet — skip

      const uint32_t elapsed = now - entries[i].lastSeenMs;
      if (elapsed >= deviceTimeoutMs) {
        const uint8_t typeShift = entries[i].typeShift;
        const uint8_t transportID = entries[i].transportID;
        entries[i].active = false;
        entries[i].typeShift = 0;
        entries[i].transportID = 0;
        count--;
        if (disconnectedCallback) {
          disconnectedCallback(typeShift, transportID,
                               disconnectedCallbackContext);
        }
      }
    }
  }

  /**
   * @brief Sets the function called when a device is added.
   *
   * @param cb The function, or nullptr; replaces any previous one.
   * @param context Pointer passed back to `cb` on every call.
   */
  void onDeviceConnected(DeviceConnectedCallback cb, void *context = nullptr) {
    connectedCallback = cb;
    connectedCallbackContext = context;
  }

  /**
   * @brief Sets the function called when a device is removed.
   *
   * @param cb The function, or nullptr; replaces any previous one.
   * @param context Pointer passed back to `cb` on every call.
   */
  void onDeviceDisconnected(DeviceDisconnectedCallback cb,
                            void *context = nullptr) {
    disconnectedCallback = cb;
    disconnectedCallbackContext = context;
  }

  /**
   * @brief Returns whether a device is connected.
   *
   * Inside the disconnected callback it already returns false for the
   * device being removed.
   *
   * @param typeShift The device's type number.
   * @return true from the device's announcement until it is removed.
   */
  bool isConnected(uint8_t typeShift) const {
    return findIndex(typeShift) >= 0;
  }

  /**
   * @brief Returns the transport a connected device was last announced on.
   *
   * @param typeShift The device's type number.
   * @return The transport ID, or ProtocolConstants::TRANSPORT_ID_NONE if
   *         the device isn't connected. No transport has that ID, so a send
   *         to it fails.
   */
  uint8_t transportIDFor(uint8_t typeShift) const {
    const int16_t idx = findIndex(typeShift);
    if (idx < 0)
      return ProtocolConstants::TRANSPORT_ID_NONE;
    return entries[idx].transportID;
  }

  /**
   * @brief Returns how many devices are connected.
   *
   * @return From 0 to `MAX_DISCOVERED_DEVICES`.
   */
  uint8_t connectedCount() const { return count; }

  /**
   * @brief Removes every device last announced on a transport, running the
   *        disconnected callback for each.
   *
   * OpxDevice::end() and OpxSession::disconnect() call it for the transport
   * they close. Each device is removed before its callback runs, as in
   * checkTimeouts().
   *
   * @param transportID The transport.
   */
  void removeByTransport(uint8_t transportID) {
    for (uint8_t i = 0; i < MAX_DISCOVERED_DEVICES; i++) {
      if (entries[i].active && entries[i].transportID == transportID) {
        const uint8_t typeShift = entries[i].typeShift;
        entries[i].active = false;
        entries[i].typeShift = 0;
        entries[i].transportID = 0;
        count--;
        if (disconnectedCallback) {
          disconnectedCallback(typeShift, transportID,
                               disconnectedCallbackContext);
        }
      }
    }
  }

  /**
   * @brief Removes every device, running the disconnected callback for each
   *        after removing it.
   *
   * OpxDevice::endAll() and OpxSession::disconnectAll() call it.
   */
  void clear() {
    for (uint8_t i = 0; i < MAX_DISCOVERED_DEVICES; i++) {
      if (!entries[i].active)
        continue;
      const uint8_t typeShift = entries[i].typeShift;
      const uint8_t transportID = entries[i].transportID;
      entries[i].active = false;
      entries[i].typeShift = 0;
      entries[i].transportID = 0;
      count--;
      if (disconnectedCallback) {
        disconnectedCallback(typeShift, transportID,
                             disconnectedCallbackContext);
      }
    }
  }
};
