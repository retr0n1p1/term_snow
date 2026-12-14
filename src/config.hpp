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

struct ShovelerConfig {
    bool enabled = true;
    float walk_speed = 7.0f;            // columns per second
    float shovel_speed = 2.8f;          // shovel cycles per second
    float scoop_amount = 8.0f;          // snow sub-levels removed per scoop
    int clean_height = 5;               // bottom rows reachable by shoveler
    float snow_threshold = 1.0f;        // min snow level to trigger cleaning
    bool throw_snow = true;             // toss snow particles when shoveling
    float angry_duration = 2.0f;        // seconds spent gesturing angrily
    float angry_cooldown = 10.0f;       // strict cooldown (seconds) after rage ends before raging again
    float gesture_speed = 6.0f;         // angry animation frames per second
    float avalanche_trigger = 5.0f;     // falling snow volume above shoveler triggering rage
    float rant_chance = 0.12f;          // chance to rant after shoveling bursts (respects cooldown)
    RgbColor color{255, 209, 102};      // jacket color
    RgbColor hat_color{230, 57, 70};    // winter hat color
    RgbColor pants_color{61, 90, 128};  // pants color
    RgbColor handle_color{198, 139, 89};// wooden spade handle color
    RgbColor shovel_color{184, 199, 209}; // steel spade blade color
    RgbColor angry_color{255, 107, 107};  // exclamation / angry tint color
    std::vector<std::string> exclamations = {"?!", "#@!", "!!", ">:(", "BRR!", "HEY!"};
};

struct Config {
    int fps = 20;
    FlakesConfig flakes;
    SnowCapsConfig snow_caps;
    ShovelerConfig shoveler;

    static Config load(const std::string& explicit_path = "");
    static RgbColor parseColor(const std::string& value, const RgbColor& fallback);
};

} // namespace snowterm
