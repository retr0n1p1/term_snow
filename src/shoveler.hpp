#pragma once

#include "config.hpp"
#include "snow_engine.hpp"

#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace snowterm {

struct SubpixelCell {
    int row = 0;
    int col = 0;
    bool has_top = false;
    bool has_bottom = false;
    RgbColor top_color;
    RgbColor bottom_color;
};

struct TextLabelCell {
    int row = 0;
    int col = 0;
    std::string utf8;
    RgbColor color;
    bool bold = true;
};

struct ThrownParticle {
    float x = 0.0f;
    float y = 0.0f;
    float vx = 0.0f;
    float vy = 0.0f;
    float life = 0.0f;
    size_t symbol_idx = 0;
};

class Shoveler {
public:
    enum class State {
        Idle,
        Walking,
        Shoveling,
        Angry
    };

    Shoveler(int rows, int cols, const Config& config);

    void resize(int rows, int cols);
    void update(float dt, SnowEngine& snow, const std::vector<uint8_t>& text_mask);

    bool isEnabled() const { return config_.shoveler.enabled; }
    State state() const { return state_; }
    int centerCol() const;
    float angryCooldownRemaining() const { return angry_cooldown_; }

    std::vector<SubpixelCell> buildSubpixelSprite() const;
    std::vector<TextLabelCell> buildExclamation() const;
    const std::vector<ThrownParticle>& thrownParticles() const { return particles_; }

private:
    int findNearestSnowColumn(const SnowEngine& snow, const std::vector<uint8_t>& text_mask) const;
    void triggerAngry(bool severe_avalanche);
    void spawnThrownSnow(int row, int col, int dir);
    void updateParticles(float dt);
    float randRange(float lo, float hi);

    int rows_ = 0;
    int cols_ = 0;
    Config config_;

    State state_ = State::Idle;
    float x_ = 6.0f;
    int facing_ = 1; // +1 right, -1 left
    int target_col_ = -1;

    float walk_anim_ = 0.0f;
    float shovel_phase_ = 0.0f;
    bool scoop_done_this_cycle_ = false;
    int scoops_since_rant_ = 0;

    float angry_timer_ = 0.0f;
    float angry_cooldown_ = 0.0f;
    float gesture_anim_ = 0.0f;
    bool severe_rage_ = false;
    std::string current_exclamation_;

    float avalanche_accum_ = 0.0f;
    float head_flake_annoyance_ = 0.0f;

    std::vector<ThrownParticle> particles_;
    std::mt19937 rng_;
};

} // namespace snowterm
