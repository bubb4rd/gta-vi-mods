#pragma once

#include <cstdint>
#include <vector>

namespace phone_dnd {

inline constexpr uint32_t kIconSize = 128u;

// Generates a crisp 128x128 anti-aliased RGBA8 iFruit phone app tile icon.
// - active == false: dark matte slate tile with muted cool-grey crescent moon.
// - active == true:  deep twilight indigo-violet tile with bright luminous moon
//                    and subtle active glow ring so the player sees at a glance
//                    that Do Not Disturb is switched on.
[[nodiscard]] std::vector<uint8_t> generate_dnd_icon_rgba(bool active);

} // namespace phone_dnd
