#pragma once

#include "config.hpp"
#include "vterm_screen.hpp"

#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace snowterm {

struct Flake {
    float x = 0.0f;
    float y = 0.0f;
    float vx = 0.0f;
    float target_vx = 0.0f;
    float vy = 6.0f;
    float drift_timer = 0.0f;
    size_t symbol_idx = 0;
};

class SnowEngine {
public:
    SnowEngine(int rows, int cols, const Config& config);

    void resize(int rows, int cols);
    void clear();

    void update(float dt,
                const std::vector<uint8_t>& text_mask,
                const std::vector<ScrollEvent>& scroll_events);

    int rows() const { return rows_; }
    int cols() const { return cols_; }

    // Returns discrete snow cap level 0..8 for cell (row, col)
    int snowLevel(int row, int col) const;

    // Returns Unicode block glyph for level 1..8 (empty for 0)
    static const char* levelGlyph(int level);

    const std::vector<Flake>& flakes() const { return flakes_; }
    const std::string& flakeSymbol(size_t idx) const;

    // Shoveler interaction APIs
    float columnSnowInBottom(int col, int clean_height, const std::vector<uint8_t>& text_mask) const;
    float scoopBottomSnow(int col, int clean_height, float amount, const std::vector<uint8_t>& text_mask);
    float fallingSnowVolume(int col_min, int col_max) const;
    void resetFallingSnow();
    int countFlakesInRect(int row_min, int row_max, int col_min, int col_max) const;

private:
    size_t idx(int row, int col) const {
        return static_cast<size_t>(row * cols_ + col);
    }

    bool inBounds(int row, int col) const {
        return row >= 0 && row < rows_ && col >= 0 && col < cols_;
    }

    bool isText(const std::vector<uint8_t>& mask, int row, int col) const {
        if (!inBounds(row, col)) return false;
        return mask[idx(row, col)] != 0;
    }

    bool hasSolidSupportBelow(const std::vector<uint8_t>& mask, int row, int col) const;
    float getStackHeightFrom(const std::vector<uint8_t>& mask, int base_row, int col) const;
    float getColumnCapHeightAt(const std::vector<uint8_t>& mask, int row, int col) const;
    float addSnowToStack(const std::vector<uint8_t>& mask, int base_row, int col, float amount);
    float removeSnowFromStackTop(const std::vector<uint8_t>& mask, int base_row, int col, float amount);

    void handleScrollEvents(const std::vector<uint8_t>& mask,
                            const std::vector<ScrollEvent>& scroll_events);
    void displaceFromText(const std::vector<uint8_t>& mask);
    void spawnFlakes(float dt);
    void updateFlakes(float dt, const std::vector<uint8_t>& mask);
    void applyGravity(float dt, const std::vector<uint8_t>& mask);
    void applyRounding(float dt, const std::vector<uint8_t>& mask);
    void enforceMaxHeight(const std::vector<uint8_t>& mask);
    void applyMelting(float dt);
    void spawnDetachedFlake(int row, int col);

    float randRange(float lo, float hi);

    int rows_ = 0;
    int cols_ = 0;
    Config config_;

    // Continuous snow height 0.0..8.0 per cell
    std::vector<float> snow_;
    std::vector<float> falling_snow_col_;
    std::vector<Flake> flakes_;

    float spawn_accum_ = 0.0f;
    float global_wind_ = 0.0f;
    float wind_target_ = 0.0f;
    float wind_timer_ = 0.0f;
    uint64_t tick_count_ = 0;

    std::mt19937 rng_;
};

} // namespace snowterm
