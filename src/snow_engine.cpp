#include "snow_engine.hpp"

#include <algorithm>
#include <cmath>

namespace snowterm {

namespace {

constexpr float kCellMaxSnow = 8.0f;
constexpr float kEps = 0.001f;

constexpr const char* kSnowGlyphs[9] = {
    "",
    "\xE2\x96\x81", // ▁ U+2581
    "\xE2\x96\x82", // ▂ U+2582
    "\xE2\x96\x83", // ▃ U+2583
    "\xE2\x96\x84", // ▄ U+2584
    "\xE2\x96\x85", // ▅ U+2585
    "\xE2\x96\x86", // ▆ U+2586
    "\xE2\x96\x87", // ▇ U+2587
    "\xE2\x96\x88"  // █ U+2588
};

} // namespace

SnowEngine::SnowEngine(int rows, int cols, const Config& config)
    : rows_(std::max(1, rows)),
      cols_(std::max(1, cols)),
      config_(config),
      snow_(static_cast<size_t>(rows_ * cols_), 0.0f),
      falling_snow_col_(static_cast<size_t>(cols_), 0.0f),
      rng_(std::random_device{}()) {
}

void SnowEngine::resize(int rows, int cols) {
    int new_rows = std::max(1, rows);
    int new_cols = std::max(1, cols);

    std::vector<float> next(static_cast<size_t>(new_rows * new_cols), 0.0f);
    int copy_rows = std::min(rows_, new_rows);
    int copy_cols = std::min(cols_, new_cols);

    for (int r = 0; r < copy_rows; ++r) {
        for (int c = 0; c < copy_cols; ++c) {
            next[static_cast<size_t>(r * new_cols + c)] = snow_[idx(r, c)];
        }
    }

    snow_ = std::move(next);
    rows_ = new_rows;
    cols_ = new_cols;
    falling_snow_col_.assign(static_cast<size_t>(cols_), 0.0f);

    flakes_.erase(
        std::remove_if(flakes_.begin(), flakes_.end(), [this](const Flake& f) {
            return f.y < 0.0f || f.y >= static_cast<float>(rows_) ||
                   f.x < 0.0f || f.x >= static_cast<float>(cols_);
        }),
        flakes_.end());
}

void SnowEngine::clear() {
    std::fill(snow_.begin(), snow_.end(), 0.0f);
    std::fill(falling_snow_col_.begin(), falling_snow_col_.end(), 0.0f);
    flakes_.clear();
}

float SnowEngine::columnSnowInBottom(int col, int clean_height, const std::vector<uint8_t>& text_mask) const {
    if (col < 0 || col >= cols_ || static_cast<int>(text_mask.size()) != rows_ * cols_) {
        return 0.0f;
    }
    int min_row = std::max(0, rows_ - std::max(1, clean_height));
    float total = 0.0f;
    for (int r = rows_ - 1; r >= min_row; --r) {
        if (isText(text_mask, r, col)) break;
        total += snow_[idx(r, col)];
    }
    return total;
}

float SnowEngine::scoopBottomSnow(int col, int clean_height, float amount, const std::vector<uint8_t>& text_mask) {
    if (col < 0 || col >= cols_ || amount <= kEps || static_cast<int>(text_mask.size()) != rows_ * cols_) {
        return 0.0f;
    }
    int min_row = std::max(0, rows_ - std::max(1, clean_height));

    // Find highest reachable row before hitting text
    int top_reachable = rows_ - 1;
    for (int r = rows_ - 1; r >= min_row; --r) {
        if (isText(text_mask, r, col)) break;
        top_reachable = r;
    }
    if (isText(text_mask, rows_ - 1, col)) return 0.0f;

    float remaining = amount;
    float scooped = 0.0f;
    // Remove from top of the bottom snow pile downward so no snow floats awkwardly
    for (int r = top_reachable; r <= rows_ - 1 && remaining > kEps; ++r) {
        float& cell = snow_[idx(r, col)];
        if (cell <= kEps) continue;
        float take = std::min(remaining, cell);
        cell -= take;
        if (cell < kEps) cell = 0.0f;
        remaining -= take;
        scooped += take;
    }
    return scooped;
}

float SnowEngine::fallingSnowVolume(int col_min, int col_max) const {
    if (falling_snow_col_.empty()) return 0.0f;
    int lo = std::clamp(col_min, 0, cols_ - 1);
    int hi = std::clamp(col_max, 0, cols_ - 1);
    float total = 0.0f;
    for (int c = lo; c <= hi; ++c) {
        total += falling_snow_col_[static_cast<size_t>(c)];
    }
    return total;
}

void SnowEngine::resetFallingSnow() {
    std::fill(falling_snow_col_.begin(), falling_snow_col_.end(), 0.0f);
}

int SnowEngine::countFlakesInRect(int row_min, int row_max, int col_min, int col_max) const {
    int count = 0;
    for (const auto& f : flakes_) {
        int r = static_cast<int>(std::floor(f.y));
        int c = static_cast<int>(std::floor(f.x));
        if (r >= row_min && r <= row_max && c >= col_min && c <= col_max) {
            ++count;
        }
    }
    return count;
}

int SnowEngine::snowLevel(int row, int col) const {
    if (!inBounds(row, col)) return 0;
    float v = snow_[idx(row, col)];
    if (v <= 0.05f) return 0;
    return std::clamp(static_cast<int>(std::ceil(v - 0.05f)), 1, 8);
}

const char* SnowEngine::levelGlyph(int level) {
    if (level < 0 || level > 8) return "";
    return kSnowGlyphs[level];
}

const std::string& SnowEngine::flakeSymbol(size_t idx_val) const {
    static const std::string kFallback = "*";
    if (config_.flakes.symbols.empty()) return kFallback;
    return config_.flakes.symbols[idx_val % config_.flakes.symbols.size()];
}

float SnowEngine::randRange(float lo, float hi) {
    if (lo >= hi) return lo;
    std::uniform_real_distribution<float> dist(lo, hi);
    return dist(rng_);
}

bool SnowEngine::hasSolidSupportBelow(const std::vector<uint8_t>& mask, int row, int col) const {
    if (row >= rows_ - 1) return true;
    return isText(mask, row + 1, col);
}

float SnowEngine::getStackHeightFrom(const std::vector<uint8_t>& mask, int base_row, int col) const {
    float total = 0.0f;
    for (int r = base_row; r >= 0; --r) {
        if (isText(mask, r, col)) break;
        float val = snow_[idx(r, col)];
        if (val <= kEps) break;
        total += val;
        if (val < kCellMaxSnow - 0.05f) break;
    }
    return total;
}

float SnowEngine::getColumnCapHeightAt(const std::vector<uint8_t>& mask, int row, int col) const {
    // Walk downward to find the solid base (text or bottom border) supporting (row, col)
    int base = row;
    while (base < rows_ - 1 && !isText(mask, base + 1, col)) {
        if (snow_[idx(base + 1, col)] <= kEps) {
            break;
        }
        ++base;
    }
    return getStackHeightFrom(mask, base, col);
}

float SnowEngine::addSnowToStack(const std::vector<uint8_t>& mask, int base_row, int col, float amount) {
    if (amount <= kEps) return 0.0f;

    float current_height = getStackHeightFrom(mask, base_row, col);
    float max_h = static_cast<float>(config_.snow_caps.max_height);
    float allowed = std::max(0.0f, max_h - current_height);
    float remaining = std::min(amount, allowed);
    float added_total = 0.0f;

    for (int r = base_row; r >= 0 && remaining > kEps; --r) {
        if (isText(mask, r, col)) break;
        float space = kCellMaxSnow - snow_[idx(r, col)];
        if (space > kEps) {
            float put = std::min(remaining, space);
            snow_[idx(r, col)] += put;
            remaining -= put;
            added_total += put;
        }
        if (snow_[idx(r, col)] < kCellMaxSnow - 0.05f) {
            break;
        }
    }

    return added_total;
}

float SnowEngine::removeSnowFromStackTop(const std::vector<uint8_t>& mask, int base_row, int col, float amount) {
    if (amount <= kEps) return 0.0f;

    // Find top cell of contiguous stack above base_row
    int top = base_row;
    while (top > 0 && !isText(mask, top - 1, col) &&
           snow_[idx(top, col)] >= kCellMaxSnow - 0.05f &&
           snow_[idx(top - 1, col)] > kEps) {
        --top;
    }

    float remaining = amount;
    float removed_total = 0.0f;
    for (int r = top; r <= base_row && remaining > kEps; ++r) {
        float take = std::min(remaining, snow_[idx(r, col)]);
        snow_[idx(r, col)] -= take;
        if (snow_[idx(r, col)] < kEps) snow_[idx(r, col)] = 0.0f;
        remaining -= take;
        removed_total += take;
    }
    return removed_total;
}

void SnowEngine::spawnDetachedFlake(int row, int col) {
    if (static_cast<int>(flakes_.size()) >= config_.flakes.max_flakes) return;
    if (!inBounds(row, col)) return;

    Flake f;
    f.x = static_cast<float>(col) + randRange(0.15f, 0.85f);
    f.y = static_cast<float>(row) + randRange(0.0f, 0.5f);
    float var = config_.flakes.fall_speed_variance;
    f.vy = config_.flakes.fall_speed * randRange(std::max(0.2f, 1.0f - var), 1.0f + var);
    f.vx = randRange(-config_.flakes.horizontal_drift * 0.5f, config_.flakes.horizontal_drift * 0.5f);
    f.target_vx = f.vx;
    f.drift_timer = config_.flakes.drift_change_frequency > 0.0f
                        ? randRange(0.2f, 1.0f) / config_.flakes.drift_change_frequency
                        : 10.0f;
    f.symbol_idx = static_cast<size_t>(rng_() % std::max<size_t>(1, config_.flakes.symbols.size()));
    flakes_.push_back(f);
}

void SnowEngine::handleScrollEvents(const std::vector<uint8_t>& mask,
                                    const std::vector<ScrollEvent>& scroll_events) {
    for (const auto& ev : scroll_events) {
        if (ev.delta_up <= 0) continue;

        int top = std::clamp(ev.top, 0, rows_);
        int bottom = std::clamp(ev.bottom, 0, rows_);
        int left = std::clamp(ev.left, 0, cols_);
        int right = std::clamp(ev.right, 0, cols_);

        // When screen scrolls up, snow cells overlapped by moving text are shaken loose
        // downward into newly empty cells so they cascade down under gravity.
        for (int r = bottom - 1; r >= top; --r) {
            for (int c = left; c < right; ++c) {
                float amount = snow_[idx(r, c)];
                if (amount <= kEps) continue;

                if (isText(mask, r, c)) {
                    snow_[idx(r, c)] = 0.0f;

                    // Drop displaced snow to the cell below if empty, triggering cascade
                    if (r + 1 < rows_ && !isText(mask, r + 1, c)) {
                        float space = kCellMaxSnow - snow_[idx(r + 1, c)];
                        float put = std::min(amount, space);
                        snow_[idx(r + 1, c)] += put;
                        falling_snow_col_[static_cast<size_t>(c)] += put;
                        if (amount - put > 1.0f && randRange(0.0f, 1.0f) < 0.35f) {
                            spawnDetachedFlake(r + 1, c);
                        }
                    } else if (randRange(0.0f, 1.0f) < 0.25f) {
                        spawnDetachedFlake(std::max(0, r - 1), c);
                    }
                } else if (!hasSolidSupportBelow(mask, r, c) &&
                           snow_[idx(std::min(rows_ - 1, r + 1), c)] < kCellMaxSnow - 0.05f) {
                    // Snow cap lost text support below; occasionally shed a loose flake
                    if (amount > 2.0f && randRange(0.0f, 1.0f) < 0.15f) {
                        snow_[idx(r, c)] = std::max(0.0f, amount - 0.5f);
                        spawnDetachedFlake(r, c);
                    }
                }
            }
        }
    }
}

void SnowEngine::displaceFromText(const std::vector<uint8_t>& mask) {
    // Guarantee snow never renders on top of solid text cells
    for (int r = rows_ - 1; r >= 0; --r) {
        for (int c = 0; c < cols_; ++c) {
            if (isText(mask, r, c) && snow_[idx(r, c)] > kEps) {
                float amount = snow_[idx(r, c)];
                snow_[idx(r, c)] = 0.0f;
                if (r + 1 < rows_ && !isText(mask, r + 1, c)) {
                    float space = kCellMaxSnow - snow_[idx(r + 1, c)];
                    snow_[idx(r + 1, c)] += std::min(amount, space);
                }
            }
        }
    }
}

void SnowEngine::spawnFlakes(float dt) {
    if (config_.flakes.max_flakes <= 0 || config_.flakes.spawn_rate <= 0.0f) return;

    // Scale spawn rate with terminal width relative to 80 columns and reference 20 FPS
    float rate_per_sec = config_.flakes.spawn_rate * 20.0f * (static_cast<float>(cols_) / 80.0f);
    spawn_accum_ += rate_per_sec * dt;

    int to_spawn = static_cast<int>(spawn_accum_);
    spawn_accum_ -= static_cast<float>(to_spawn);

    float var = config_.flakes.fall_speed_variance;
    float drift = config_.flakes.horizontal_drift;
    float freq = config_.flakes.drift_change_frequency;

    for (int i = 0; i < to_spawn; ++i) {
        if (static_cast<int>(flakes_.size()) >= config_.flakes.max_flakes) break;

        Flake f;
        f.x = randRange(0.0f, static_cast<float>(cols_) - 0.001f);
        f.y = 0.0f;
        f.vy = config_.flakes.fall_speed * randRange(std::max(0.2f, 1.0f - var), 1.0f + var);
        f.vx = global_wind_ + randRange(-drift, drift) * 0.6f;
        f.target_vx = global_wind_ + randRange(-drift, drift);
        f.drift_timer = freq > 0.0f ? randRange(0.2f, 1.2f) / freq : 10.0f;
        f.symbol_idx = static_cast<size_t>(rng_() % std::max<size_t>(1, config_.flakes.symbols.size()));
        flakes_.push_back(f);
    }
}

void SnowEngine::updateFlakes(float dt, const std::vector<uint8_t>& mask) {
    float drift = config_.flakes.horizontal_drift;
    float freq = config_.flakes.drift_change_frequency;

    // Slowly evolving ambient breeze shared gently among flakes
    if (freq > 0.0f && drift > 0.0f) {
        wind_timer_ -= dt;
        if (wind_timer_ <= 0.0f) {
            wind_target_ = randRange(-drift * 0.45f, drift * 0.45f);
            wind_timer_ = randRange(2.0f, 5.0f) / std::max(0.2f, freq);
        }
        global_wind_ += (wind_target_ - global_wind_) * std::min(1.0f, dt * 1.5f);
    } else {
        global_wind_ = 0.0f;
    }

    auto trySettleAt = [&](int r, int c) -> bool {
        if (!inBounds(r, c) || isText(mask, r, c)) return false;

        // Check settling condition: below is text, bottom edge, or snow level 8
        bool supported = (r == rows_ - 1) ||
                         isText(mask, r + 1, c) ||
                         (snowLevel(r + 1, c) >= 8);
        if (!supported) return false;

        while (snow_[idx(r, c)] >= kCellMaxSnow - 0.05f) {
            if (r > 0 && !isText(mask, r - 1, c)) {
                --r;
            } else {
                return true; // consume flake
            }
        }

        // Find solid base row supporting (r, c)
        int base = r;
        while (base < rows_ - 1 && !isText(mask, base + 1, c) && snow_[idx(base + 1, c)] > kEps) {
            ++base;
        }

        float cap_h = getStackHeightFrom(mask, base, c);
        float max_h = static_cast<float>(config_.snow_caps.max_height);

        if (cap_h < max_h - kEps) {
            addSnowToStack(mask, base, c, config_.snow_caps.accumulation_speed);
            return true;
        }

        // At max height: try rolling off to an adjacent lower column
        int dirs[2] = {-1, 1};
        if ((rng_() & 1u) != 0u) std::swap(dirs[0], dirs[1]);
        for (int dc : dirs) {
            int nc = c + dc;
            if (inBounds(base, nc) && !isText(mask, base, nc)) {
                float nbr_h = getStackHeightFrom(mask, base, nc);
                if (nbr_h < max_h - kEps) {
                    if (addSnowToStack(mask, base, nc, config_.snow_caps.accumulation_speed) > kEps) {
                        return true;
                    }
                }
            }
        }

        return true; // cap saturated, absorb flake
    };

    size_t write_idx = 0;
    for (size_t i = 0; i < flakes_.size(); ++i) {
        Flake f = flakes_[i];

        if (freq > 0.0f && drift > 0.0f) {
            f.drift_timer -= dt;
            if (f.drift_timer <= 0.0f) {
                f.target_vx = global_wind_ + randRange(-drift, drift);
                f.target_vx = std::clamp(f.target_vx, -drift * 1.25f, drift * 1.25f);
                f.drift_timer = randRange(0.4f, 1.5f) / freq;
            }
            f.vx += (f.target_vx - f.vx) * std::min(1.0f, dt * 4.0f);
        } else {
            f.vx = 0.0f;
        }

        // Sub-step vertical motion so flakes never skip over 1-row text lines
        int steps = std::max(1, static_cast<int>(std::ceil(f.vy * dt / 0.45f)));
        float step_dt = dt / static_cast<float>(steps);
        bool alive = true;

        for (int s = 0; s < steps && alive; ++s) {
            int prev_r = static_cast<int>(std::floor(f.y));
            int prev_c = static_cast<int>(std::floor(f.x));

            f.x += f.vx * step_dt;
            f.y += f.vy * step_dt;

            // Wrap horizontally
            float fcols = static_cast<float>(cols_);
            while (f.x < 0.0f) f.x += fcols;
            while (f.x >= fcols) f.x -= fcols;

            if (f.y >= static_cast<float>(rows_)) {
                int c = std::clamp(static_cast<int>(std::floor(f.x)), 0, cols_ - 1);
                trySettleAt(rows_ - 1, c);
                alive = false;
                break;
            }

            int r = std::clamp(static_cast<int>(std::floor(f.y)), 0, rows_ - 1);
            int c = std::clamp(static_cast<int>(std::floor(f.x)), 0, cols_ - 1);

            // Landed directly onto the top edge of text from an empty cell above
            if (isText(mask, r, c)) {
                if (prev_r == r - 1 && inBounds(prev_r, c) && !isText(mask, prev_r, c)) {
                    trySettleAt(prev_r, c);
                    alive = false;
                    break;
                }
                if (prev_r == r - 1 && inBounds(prev_r, prev_c) && !isText(mask, prev_r, prev_c)) {
                    trySettleAt(prev_r, prev_c);
                    alive = false;
                    break;
                }
                // Drifted sideways into text: continue falling behind text
                continue;
            }

            // Inside an empty cell: check if we hit full snow or a supporting surface below
            if (snowLevel(r, c) >= 8) {
                trySettleAt(r, c);
                alive = false;
                break;
            }

            bool below_supports = (r == rows_ - 1) ||
                                  isText(mask, r + 1, c) ||
                                  (snowLevel(r + 1, c) >= 8);
            if (below_supports) {
                // Settle once flake reaches the current snow surface inside cell (r, c)
                float surface_y = static_cast<float>(r + 1) - (snow_[idx(r, c)] / kCellMaxSnow);
                if (f.y >= surface_y - 0.1f) {
                    trySettleAt(r, c);
                    alive = false;
                    break;
                }
            }
        }

        if (alive) {
            flakes_[write_idx++] = f;
        }
    }

    flakes_.resize(write_idx);
}

void SnowEngine::applyGravity(float dt, const std::vector<uint8_t>& mask) {
    // Snow caps without solid support below fall at snow_caps.fall_speed rows/sec
    float max_transfer = config_.snow_caps.fall_speed * kCellMaxSnow * dt;
    if (max_transfer <= kEps) return;

    for (int r = rows_ - 2; r >= 0; --r) {
        for (int c = 0; c < cols_; ++c) {
            float cur = snow_[idx(r, c)];
            if (cur <= kEps) continue;
            if (isText(mask, r + 1, c)) continue;

            float below = snow_[idx(r + 1, c)];
            if (below < kCellMaxSnow - kEps) {
                float transfer = std::min({cur, kCellMaxSnow - below, max_transfer});
                snow_[idx(r, c)] -= transfer;
                if (snow_[idx(r, c)] < kEps) snow_[idx(r, c)] = 0.0f;
                snow_[idx(r + 1, c)] += transfer;
                falling_snow_col_[static_cast<size_t>(c)] += transfer;
            }
        }
    }
}

void SnowEngine::applyRounding(float dt, const std::vector<uint8_t>& mask) {
    float max_slope = static_cast<float>(config_.snow_caps.rounding);
    float slide_speed = std::max(0.75f, 10.0f * dt);

    bool left_to_right = ((tick_count_ & 1u) == 0u);

    for (int r = rows_ - 1; r >= 0; --r) {
        for (int step = 0; step < cols_; ++step) {
            int c = left_to_right ? step : (cols_ - 1 - step);

            if (isText(mask, r, c)) continue;
            if (snow_[idx(r, c)] <= kEps) continue;
            if (!hasSolidSupportBelow(mask, r, c)) continue;

            float h_self = getStackHeightFrom(mask, r, c);
            if (h_self <= max_slope + 0.05f) continue;

            int dirs[2] = {-1, 1};
            if (((tick_count_ + static_cast<uint64_t>(c) + static_cast<uint64_t>(r)) & 1u) != 0u) {
                std::swap(dirs[0], dirs[1]);
            }

            for (int dc : dirs) {
                int nc = c + dc;
                if (nc < 0 || nc >= cols_) continue;
                if (isText(mask, r, nc)) continue;

                float h_nbr = hasSolidSupportBelow(mask, r, nc)
                                  ? getStackHeightFrom(mask, r, nc)
                                  : snow_[idx(r, nc)];

                float diff = h_self - h_nbr;
                if (diff > max_slope + 0.05f) {
                    float desired = std::min((diff - max_slope) * 0.5f, slide_speed);

                    float added = 0.0f;
                    if (hasSolidSupportBelow(mask, r, nc)) {
                        added = addSnowToStack(mask, r, nc, desired);
                    } else {
                        // Edge of word/line: spill into unsupported neighbor cell so it falls down
                        float space = kCellMaxSnow - snow_[idx(r, nc)];
                        added = std::min(desired, space);
                        snow_[idx(r, nc)] += added;
                    }

                    if (added > kEps) {
                        float removed = removeSnowFromStackTop(mask, r, c, added);
                        h_self -= removed;
                    }
                }
            }
        }
    }
}

void SnowEngine::enforceMaxHeight(const std::vector<uint8_t>& mask) {
    float max_h = static_cast<float>(config_.snow_caps.max_height);
    for (int r = rows_ - 1; r >= 0; --r) {
        for (int c = 0; c < cols_; ++c) {
            if (isText(mask, r, c) || snow_[idx(r, c)] <= kEps) continue;
            if (!hasSolidSupportBelow(mask, r, c)) continue;

            float h = getStackHeightFrom(mask, r, c);
            if (h > max_h + kEps) {
                removeSnowFromStackTop(mask, r, c, h - max_h);
            }
        }
    }
}

void SnowEngine::applyMelting(float dt) {
    float melt = config_.snow_caps.melt_rate * dt;
    if (melt <= 0.0f) return;

    // Melt only exposed top surfaces so caps recede cleanly from top to bottom
    for (int r = 0; r < rows_; ++r) {
        for (int c = 0; c < cols_; ++c) {
            if (snow_[idx(r, c)] <= kEps) continue;
            bool exposed_top = (r == 0) || (snow_[idx(r - 1, c)] <= kEps);
            if (exposed_top) {
                snow_[idx(r, c)] = std::max(0.0f, snow_[idx(r, c)] - melt);
            }
        }
    }
}

void SnowEngine::update(float dt,
                        const std::vector<uint8_t>& text_mask,
                        const std::vector<ScrollEvent>& scroll_events) {
    if (static_cast<int>(text_mask.size()) != rows_ * cols_) return;

    dt = std::clamp(dt, 0.0f, 0.1f);
    ++tick_count_;

    if (!scroll_events.empty()) {
        handleScrollEvents(text_mask, scroll_events);
    }

    displaceFromText(text_mask);
    if (dt <= 0.0f) return;

    applyGravity(dt, text_mask);
    spawnFlakes(dt);
    updateFlakes(dt, text_mask);
    applyRounding(dt, text_mask);
    enforceMaxHeight(text_mask);
    applyMelting(dt);
}

} // namespace snowterm
