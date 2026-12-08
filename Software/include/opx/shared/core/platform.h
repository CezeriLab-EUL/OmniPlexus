//
// Created by dunamis on 23/02/2026.
//

/**
 * @file
 * @brief Includes the C standard library headers OmniPlexus relies on
 *        (fixed-width integers, size_t, memcpy and similar) in the form each
 *        platform supports.
 *
 * Arduino builds get the C headers (`<stdint.h>`, `<stdlib.h>`,
 * `<string.h>`). Other builds get the C++ ones (`<cstdint>`, `<cstdlib>`,
 * `<cstring>`). Either way, size_t can be written without a std:: prefix.
 *
 * It also defines `OPX_PLATFORM_AVR` when building for an AVR Arduino board,
 * such as the Uno or Mega, under the same condition as `OPX_TARGET_AVR` from
 * Config.h. OmniPlexus uses it to leave out features that cost RAM these
 * boards don't have: on AVR, settings have no per-setting change callbacks
 * (OpxDevice::attachSettingCallback() returns false).
 */

#pragma once

#include "opx/shared/core/Config.h" // IWYU pragma: keep

#ifdef OPX_FRAMEWORK_ARDUINO
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
/// Makes size_t available without a prefix (Arduino builds).
using ::size_t;
#ifdef OPX_TARGET_AVR
// Described in the @file comment: Doxygen doesn't document macros because
// the Doxyfile sets ENABLE_PREPROCESSING = NO.
#define OPX_PLATFORM_AVR
#endif
#else
#include <cstdint>
#include <cstdlib>
#include <cstring>
/// Makes size_t available without the std:: prefix (non-Arduino builds).
using std::size_t;
#endif
