//
// Created by dunamis on 01/05/2026.
//

/**
 * @file
 * @brief Declares TransportManager and the TaggedFrame it delivers received
 *        frames in.
 */
#pragma once

#include "opx/shared/core/Config.h"
#include "opx/shared/core/platform.h" // IWYU pragma: keep
#include "opx/shared/interfaces/ITransport.h"
#include "opx/shared/utils/Logger.h"

/**
 * @brief Pairs a received frame with the ID of the transport it arrived on.
 *
 * TransportManager::listen() passes one to its callback for each received
 * frame. The frame's bytes belong to the transport and are only valid during
 * that call.
 */
struct TaggedFrame {
  RawData frame;       ///< The received frame.
  uint8_t transportID; ///< ID of the transport it arrived on.
};

/// Function TransportManager::listen() calls for each received frame.
/// `context` is the pointer given to TransportManager::onFrameReceived().
using TaggedFrameCallback = void (*)(const TaggedFrame &frame, void *context);

/**
 * @brief Keeps the transports of one device or session, collects the frames
 *        they receive, and sends frames through them by ID.
 *
 * Used by OpxDevice and OpxSession, through CommunicationManager; you don't
 * normally create one. For whoever does:
 * - It holds up to `MAX_TRANSPORTS` transports (Config.h), each under an ID
 *   the caller chooses, which must be unique.
 * - It doesn't own them: remove() doesn't delete a transport, and a
 *   transport must stay alive while it is registered.
 * - listen() polls every transport once and passes each complete frame,
 *   tagged with its transport's ID, to the callback set with
 *   onFrameReceived().
 *
 * **Threads.** It has no lock of its own. CommunicationManager calls listen()
 * under its listen lock, and send(), sendToAll() and firstActiveID() under
 * its send lock, so one thread can listen while another sends. add() and
 * remove() must not run while any of these is in progress on another thread.
 *
 * @keywords transport registry, transport ID, multiple transports, polling,
 *           broadcast
 */
class TransportManager {
private:
  /// @cond
  struct TransportEntry {
    ITransport *transport = nullptr;
    uint8_t id = 0;
    bool active = false;
  };
  /// @endcond

  TransportEntry entries[MAX_TRANSPORTS];
  uint8_t count = 0;
  TaggedFrameCallback frameCallback = nullptr;
  void *frameCallbackContext = nullptr;

  TransportEntry *findEntry(uint8_t id) {
    for (uint8_t i = 0; i < MAX_TRANSPORTS; i++) {
      if (entries[i].active && entries[i].id == id) {
        return &entries[i];
      }
    }
    return nullptr;
  }

public:
  /// @brief Creates an empty manager with no transports and no callback.
  TransportManager() {
    for (uint8_t i = 0; i < MAX_TRANSPORTS; i++) {
      entries[i].active = false;
    }
  }

  /**
   * @brief Sets the function listen() calls for each received frame.
   *
   * Replaces any previous one. CommunicationManager sets it in its
   * constructor.
   *
   * @param cb The function.
   * @param context Pointer passed back to `cb` on every call.
   */
  void onFrameReceived(TaggedFrameCallback cb, void *context = nullptr) {
    frameCallback = cb;
    frameCallbackContext = context;
  }

  /**
   * @brief Returns the ID of the first registered transport.
   *
   * "First" is the lowest internal slot in use. That is usually the
   * transport added earliest, but after a remove() a later add() can reuse
   * a lower slot.
   *
   * @return The ID, or ProtocolConstants::TRANSPORT_ID_DEFAULT if no
   *         transport is registered.
   */
  uint8_t firstActiveID() const {
    for (uint8_t i = 0; i < MAX_TRANSPORTS; i++) {
      if (entries[i].active)
        return entries[i].id;
    }
    return ProtocolConstants::TRANSPORT_ID_DEFAULT;
  }

  /**
   * @brief Registers a transport under an ID.
   *
   * @param transport The transport. It isn't copied or owned, so it must
   *        outlive its registration.
   * @param id The ID to send through it with, and to tag its frames with.
   * @return true if it was added; false, with an error logged, if
   *         `transport` is nullptr, `id` is
   *         ProtocolConstants::TRANSPORT_ID_DEFAULT or
   *         ProtocolConstants::TRANSPORT_ID_NONE, `MAX_TRANSPORTS` transports
   *         are already registered, or `id` is in use.
   */
  bool add(ITransport *transport, uint8_t id) {
    if (transport == nullptr) {
      LOG(LogLevel::OP_ERROR, "TransportManager: transport is null");
      return false;
    }

    // Reserved: they mean "pick one" and "none" to the send functions.
    if (id == ProtocolConstants::TRANSPORT_ID_DEFAULT ||
        id == ProtocolConstants::TRANSPORT_ID_NONE) {
      LOG(LogLevel::OP_ERROR, "TransportManager: transport ID is reserved");
      return false;
    }

    if (count >= MAX_TRANSPORTS) {
      LOG(LogLevel::OP_ERROR, "TransportManager: max transports reached");
      return false;
    }

    if (findEntry(id) != nullptr) {
      LOG(LogLevel::OP_ERROR, "TransportManager: transport ID already in use");
      return false;
    }

    for (uint8_t i = 0; i < MAX_TRANSPORTS; i++) {
      if (!entries[i].active) {
        entries[i].transport = transport;
        entries[i].id = id;
        entries[i].active = true;
        count++;
        return true;
      }
    }

    return false;
  }

  /**
   * @brief Unregisters the transport with an ID, without deleting it.
   *
   * @param id The transport's ID.
   * @return true if it was removed; false, with a warning logged, if no
   *         transport has that ID.
   */
  bool remove(uint8_t id) {
    for (uint8_t i = 0; i < MAX_TRANSPORTS; i++) {
      if (entries[i].active && entries[i].id == id) {
        entries[i].active = false;
        entries[i].transport = nullptr;
        count--;
        return true;
      }
    }
    LOG(LogLevel::OP_WARNING,
        "TransportManager: transport ID not found for removal");
    return false;
  }

  /**
   * @brief Polls every transport once and delivers the frames they complete.
   *
   * For each transport: calls ITransport::accumulate(); if a frame is then
   * complete, passes it to the onFrameReceived() callback and releases it.
   * Each call delivers at most one frame per transport, so call it often.
   * If no callback is set, it logs a warning and polls nothing.
   */
  void listen() {
    if (!frameCallback) {
      LOG(LogLevel::OP_WARNING,
          "TransportManager: no frame callback registered");
      return;
    }

    for (uint8_t i = 0; i < MAX_TRANSPORTS; i++) {
      if (!entries[i].active)
        continue;
      ITransport *transport = entries[i].transport;
      transport->accumulate();
      if (transport->hasCompleteFrame()) {
        TaggedFrame tagged;
        tagged.frame = transport->getFrame();
        tagged.transportID = entries[i].id;
        frameCallback(tagged, frameCallbackContext);
        transport->releaseFrame();
      }
    }
  }

  /**
   * @brief Sends a frame through the transport with an ID.
   *
   * @param data The frame.
   * @param transportID The transport's ID.
   * @return The transport's ITransport::send() result; false, with an error
   *         logged, if no transport has that ID.
   */
  bool send(const SerializedData &data, uint8_t transportID) {
    TransportEntry *entry = findEntry(transportID);
    if (entry == nullptr) {
      LOG(LogLevel::OP_ERROR,
          "TransportManager: transport ID not found for send");
      return false;
    }
    return entry->transport->send(data);
  }

  /**
   * @brief Sends a frame through every registered transport.
   *
   * It is sent through every transport even if one of them fails.
   *
   * @param data The frame.
   * @return true if every send succeeded, including when no transport is
   *         registered; false if at least one failed.
   */
  bool sendToAll(const SerializedData &data) {
    bool allSucceeded = true;
    for (uint8_t i = 0; i < MAX_TRANSPORTS; i++) {
      if (!entries[i].active)
        continue;
      if (!entries[i].transport->send(data)) {
        allSucceeded = false;
      }
    }
    return allSucceeded;
  }

  /**
   * @brief Returns the transport with an ID.
   *
   * @param id The transport's ID.
   * @return The transport, or nullptr if no transport has that ID.
   */
  ITransport *get(uint8_t id) {
    TransportEntry *entry = findEntry(id);
    if (entry == nullptr)
      return nullptr;
    return entry->transport;
  }

  /// @brief Returns how many transports are registered.
  /// @return The number of transports, from 0 to `MAX_TRANSPORTS`.
  uint8_t registeredCount() const { return count; }
};
