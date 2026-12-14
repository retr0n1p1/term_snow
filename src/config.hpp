#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace snowterm {

struct RgbColor {
    uint8_t r = 255;
    uint8_t g = 255;
    uint8_t b = 255;

    bool operator==(const RgbColor& other) const {
        return r == other.r && g == other.g && b == other.b;
    }
    bool operator!=(const RgbColor& other) const {
        return !(*this == other);
    }
};

struct FlakesConfig {
    std::vector<std::string> symbols = {"*", "·", "•"};
    float fall_speed = 6.0f;            // rows per second
    float fall_speed_variance = 0.3f;   // +/- relative variance
    float horizontal_drift = 1.8f;      // max horizontal drift (cols/sec)
    float drift_change_frequency = 0.8f;// Hz (how often drift changes)
    float spawn_rate = 0.35f;           // average flakes spawned per tick per 80 cols
    int max_flakes = 120;
    RgbColor color{230, 242, 255};
};

struct SnowCapsConfig {
    int max_height = 12;                // max snow cap thickness in sub-levels (8 = 1 row, 12 = 1.5 rows)
    float accumulation_speed = 1.0f;    // sub-levels added per settled flake
    RgbColor color{255, 255, 255};
    int rounding = 2;                   // max level difference between adjacent columns
    float fall_speed = 3.0f;            // rows per second when unsupported snow falls
    float melt_rate = 0.12f;            // sub-levels melted per second
};

struct Config {
    int fps = 20;
    FlakesConfig flakes;
    SnowCapsConfig snow_caps;

    static Config load(const std::string& explicit_path = "");
    static RgbColor parseColor(const std::string& value, const RgbColor& fallback);
};

} // namespace snowterm
