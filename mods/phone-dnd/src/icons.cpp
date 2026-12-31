#include "phone_dnd/icons.hpp"

#include <algorithm>
#include <cmath>

namespace phone_dnd {
namespace {

float clamp01(float v) noexcept
{
    return std::clamp(v, 0.0f, 1.0f);
}

float smoothstep(float edge0, float edge1, float x) noexcept
{
    const float t = clamp01((x - edge0) / (edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

std::vector<uint8_t> generate_dnd_icon_rgba(bool active)
{
    std::vector<uint8_t> pixels(static_cast<std::size_t>(kIconSize) * kIconSize * 4u, 0u);
    const float half = static_cast<float>(kIconSize) * 0.5f;

    for (uint32_t y = 0u; y < kIconSize; ++y) {
        for (uint32_t x = 0u; x < kIconSize; ++x) {
            // Normalized coordinates in [-1, 1]
            const float u = (static_cast<float>(x) + 0.5f - half) / half;
            const float v = (static_cast<float>(y) + 0.5f - half) / half;
            const float rad = std::sqrt(u * u + v * v);

            // Outer soft purple glow halo when active (extends cleanly out to 0.99)
            constexpr float kBodyRadius = 0.84f;
            const float circle_d = rad - kBodyRadius;
            const float body_alpha = 1.0f - smoothstep(-0.022f, 0.022f, circle_d);

            if (!active) {
                // Inactive: sleek dark charcoal circle (radius 0.90 to match stock tiles)
                constexpr float kOffRadius = 0.90f;
                const float off_d = rad - kOffRadius;
                const float tile_alpha = 1.0f - smoothstep(-0.022f, 0.022f, off_d);
                if (tile_alpha <= 0.001f)
                    continue;

                const float grad = clamp01((v + kOffRadius) / (2.0f * kOffRadius));
                float bg_r = 0.21f * (1.0f - grad) + 0.12f * grad;
                float bg_g = 0.23f * (1.0f - grad) + 0.14f * grad;
                float bg_b = 0.30f * (1.0f - grad) + 0.19f * grad;

                const float rim = smoothstep(-0.06f, -0.03f, off_d) *
                                  (1.0f - smoothstep(-0.015f, 0.0f, off_d));
                bg_r = clamp01(bg_r + rim * 0.10f);
                bg_g = clamp01(bg_g + rim * 0.11f);
                bg_b = clamp01(bg_b + rim * 0.15f);

                const float d_outer = std::sqrt((u + 0.03f) * (u + 0.03f) + v * v) - 0.48f;
                const float d_inner =
                    std::sqrt((u - 0.21f) * (u - 0.21f) + (v + 0.13f) * (v + 0.13f)) - 0.39f;
                const float moon_d = std::max(d_outer, -d_inner);
                const float moon_alpha = 1.0f - smoothstep(-0.024f, 0.024f, moon_d);

                const float out_r = bg_r * (1.0f - moon_alpha) + 0.72f * moon_alpha;
                const float out_g = bg_g * (1.0f - moon_alpha) + 0.76f * moon_alpha;
                const float out_b = bg_b * (1.0f - moon_alpha) + 0.84f * moon_alpha;

                const std::size_t idx = (static_cast<std::size_t>(y) * kIconSize + x) * 4u;
                pixels[idx + 0u] = static_cast<uint8_t>(std::lround(clamp01(out_r) * 255.0f));
                pixels[idx + 1u] = static_cast<uint8_t>(std::lround(clamp01(out_g) * 255.0f));
                pixels[idx + 2u] = static_cast<uint8_t>(std::lround(clamp01(out_b) * 255.0f));
                pixels[idx + 3u] = static_cast<uint8_t>(std::lround(clamp01(tile_alpha) * 255.0f));
                continue;
            }

            // Active DND ON: vibrant glowing purple circle + soft outer neon aura
            // Outer halo outside body radius (rad from 0.82 -> 0.995)
            float halo_alpha = 0.0f;
            if (rad < 0.995f && rad > kBodyRadius - 0.04f) {
                const float t = clamp01((rad - kBodyRadius) / (0.995f - kBodyRadius));
                halo_alpha = std::pow(1.0f - t, 1.85f) * 0.82f;
            }

            const float final_alpha = clamp01(body_alpha + halo_alpha * (1.0f - body_alpha));
            if (final_alpha <= 0.002f)
                continue;

            // Halo color (bright luminous violet-magenta)
            const float halo_r = 0.76f;
            const float halo_g = 0.44f;
            const float halo_b = 1.00f;

            // Rich electric-purple gradient inside the circle
            const float grad = clamp01((v + kBodyRadius) / (2.0f * kBodyRadius));
            float bg_r = 0.62f * (1.0f - grad) + 0.34f * grad;
            float bg_g = 0.30f * (1.0f - grad) + 0.14f * grad;
            float bg_b = 1.00f * (1.0f - grad) + 0.84f * grad;

            // Warm luminous center bloom behind the crescent moon
            const float bloom = std::exp(-rad * rad * 2.2f) * 0.34f;
            bg_r = clamp01(bg_r + bloom * 0.82f);
            bg_g = clamp01(bg_g + bloom * 0.56f);
            bg_b = clamp01(bg_b + bloom * 1.00f);

            // Bright crisp glowing rim along the circle edge
            const float ring = smoothstep(-0.105f, -0.048f, circle_d) *
                               (1.0f - smoothstep(-0.018f, 0.015f, circle_d));
            bg_r = clamp01(bg_r + ring * 0.52f);
            bg_g = clamp01(bg_g + ring * 0.42f);
            bg_b = clamp01(bg_b + ring * 0.65f);

            // Crescent moon with soft white glow aura around the moon silhouette
            const float d_outer = std::sqrt((u + 0.03f) * (u + 0.03f) + v * v) - 0.46f;
            const float d_inner =
                std::sqrt((u - 0.20f) * (u - 0.20f) + (v + 0.12f) * (v + 0.12f)) - 0.37f;
            const float moon_d = std::max(d_outer, -d_inner);
            const float moon_glow = std::exp(-std::max(moon_d, 0.0f) * 11.0f) * 0.36f;
            bg_r = clamp01(bg_r + moon_glow * 0.90f);
            bg_g = clamp01(bg_g + moon_glow * 0.82f);
            bg_b = clamp01(bg_b + moon_glow * 1.00f);

            const float moon_alpha = 1.0f - smoothstep(-0.024f, 0.024f, moon_d);
            const float body_r = bg_r * (1.0f - moon_alpha) + 1.00f * moon_alpha;
            const float body_g = bg_g * (1.0f - moon_alpha) + 0.99f * moon_alpha;
            const float body_b = bg_b * (1.0f - moon_alpha) + 1.00f * moon_alpha;

            // Composite body over outer halo (straight alpha)
            const float out_r = (body_r * body_alpha + halo_r * halo_alpha * (1.0f - body_alpha)) / final_alpha;
            const float out_g = (body_g * body_alpha + halo_g * halo_alpha * (1.0f - body_alpha)) / final_alpha;
            const float out_b = (body_b * body_alpha + halo_b * halo_alpha * (1.0f - body_alpha)) / final_alpha;

            const std::size_t idx = (static_cast<std::size_t>(y) * kIconSize + x) * 4u;
            pixels[idx + 0u] = static_cast<uint8_t>(std::lround(clamp01(out_r) * 255.0f));
            pixels[idx + 1u] = static_cast<uint8_t>(std::lround(clamp01(out_g) * 255.0f));
            pixels[idx + 2u] = static_cast<uint8_t>(std::lround(clamp01(out_b) * 255.0f));
            pixels[idx + 3u] = static_cast<uint8_t>(std::lround(clamp01(final_alpha) * 255.0f));
        }
    }

    return pixels;
}

} // namespace phone_dnd
