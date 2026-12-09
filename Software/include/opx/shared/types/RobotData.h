//
// Created by dunamis on 27/01/2026.
//

#pragma once

#include "opx/shared/core/ValueSource.h"

#pragma pack(push, 1)
/**
 * @brief Holds the value of one of a device's settings, together with the
 *        setting's ID.
 *
 * Settings are values a device declares in its manifest, which peers can read
 * and change while it runs (configuration such as a speed limit or a gain).
 * A device sends a SettingsData whenever it broadcasts a setting, and
 * OmniPlexus passes received ones to the setting callbacks. The value itself
 * is inherited from ValueSource: read it by converting to the setting's exact
 * type.
 *
 * @keywords configuration, tuning, broadcast, setting callback
 */
struct SettingsData : public ValueSource {
  uint16_t settingsID; ///< ID of the setting, from the device's manifest.
};

/**
 * @brief Holds one value a device reports, such as a sensor reading,
 *        together with the ID of its source.
 *
 * A device sends telemetry periodically, when the value changes, or on
 * request, as set by each source's trigger in its manifest. OmniPlexus passes
 * received telemetry to the telemetry callback. The value itself is inherited
 * from ValueSource: read it by converting to the source's exact type.
 *
 * @keywords measurement, monitoring, periodic, on change
 */
struct Telemetry : public ValueSource {
  uint16_t sourceID; ///< ID of the telemetry source, from the manifest.
};

#pragma pack(pop)

static_assert(sizeof(Telemetry) == 19,
              "TelemetryData must be exactly 19 bytes");
static_assert(sizeof(SettingsData) == 19,
              "SettingsData must be exactly 19 bytes");
