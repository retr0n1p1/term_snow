#include "shoveler.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace snowterm {

namespace {

constexpr int kSpriteRows = 5;     // 5 terminal rows = 10 square subpixels tall
constexpr int kSpritePxH = kSpriteRows * 2;
constexpr int kMinRows = 7;
constexpr int kMinCols = 14;
constexpr int kEdgeMargin = 4;

RgbColor shadeColor(const RgbColor& c, float factor) {
    auto ch = [factor](uint8_t v) -> uint8_t {
        int res = static_cast<int>(std::round(static_cast<float>(v) * factor));
        return static_cast<uint8_t>(std::clamp(res, 0, 255));
    };
    return {ch(c.r), ch(c.g), ch(c.b)};
}

std::vector<std::string> splitUtf8Chars(const std::string& s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char b = static_cast<unsigned char>(s[i]);
        size_t len = 1;
        if ((b & 0x80) == 0) {
            len = 1;
        } else if ((b & 0xE0) == 0xC0) {
            len = 2;
        } else if ((b & 0xF0) == 0xE0) {
            len = 3;
        } else if ((b & 0xF8) == 0xF0) {
            len = 4;
        }
        if (i + len > s.size()) len = s.size() - i;
        out.push_back(s.substr(i, len));
        i += len;
    }
    return out;
}

class PixelCanvas {
public:
    PixelCanvas(int rows, int cols, int top_row, int center_col, int facing)
        : rows_(rows), cols_(cols), top_row_(top_row), center_col_(center_col), facing_(facing) {}

    // Plot a square subpixel at (dx from center in facing direction, py in 0..9 top-to-bottom)
    void px(int dx, int py, const RgbColor& color) {
        int c = center_col_ + (facing_ >= 0 ? dx : -dx);
        if (c < 0 || c >= cols_ || py < 0 || py >= kSpritePxH) return;
        int r = top_row_ + (py / 2);
        if (r < 0 || r >= rows_) return;

        int key = r * cols_ + c;
        auto& cell = cells_[key];
        cell.row = r;
        cell.col = c;
        if ((py & 1) == 0) {
            cell.has_top = true;
            cell.top_color = color;
        } else {
            cell.has_bottom = true;
            cell.bottom_color = color;
        }
    }

    // Plot a subpixel without horizontal facing mirror (used for symmetric angry poses)
    void rawPx(int dx, int py, const RgbColor& color) {
        int c = center_col_ + dx;
        if (c < 0 || c >= cols_ || py < 0 || py >= kSpritePxH) return;
        int r = top_row_ + (py / 2);
        if (r < 0 || r >= rows_) return;

        int key = r * cols_ + c;
        auto& cell = cells_[key];
        cell.row = r;
        cell.col = c;
        if ((py & 1) == 0) {
            cell.has_top = true;
            cell.top_color = color;
        } else {
            cell.has_bottom = true;
            cell.bottom_color = color;
        }
    }

    std::vector<SubpixelCell> finish() const {
        std::vector<SubpixelCell> out;
        out.reserve(cells_.size());
        for (const auto& kv : cells_) {
            out.push_back(kv.second);
        }
        return out;
    }

private:
    int rows_;
    int cols_;
    int top_row_;
    int center_col_;
    int facing_;
    std::unordered_map<int, SubpixelCell> cells_;
};

} // namespace

Shoveler::Shoveler(int rows, int cols, const Config& config)
    : rows_(std::max(1, rows)),
      cols_(std::max(1, cols)),
      config_(config),
      rng_(std::random_device{}()) {
    x_ = static_cast<float>(std::clamp(cols_ / 2, kEdgeMargin, std::max(kEdgeMargin, cols_ - 1 - kEdgeMargin)));
}

void Shoveler::resize(int rows, int cols) {
    rows_ = std::max(1, rows);
    cols_ = std::max(1, cols);
    int max_x = std::max(kEdgeMargin, cols_ - 1 - kEdgeMargin);
    x_ = std::clamp(x_, static_cast<float>(kEdgeMargin), static_cast<float>(max_x));
    particles_.clear();
}

int Shoveler::centerCol() const {
    return std::clamp(static_cast<int>(std::round(x_)), 0, std::max(0, cols_ - 1));
}

float Shoveler::randRange(float lo, float hi) {
    if (lo >= hi) return lo;
    std::uniform_real_distribution<float> dist(lo, hi);
    return dist(rng_);
}

int Shoveler::findNearestSnowColumn(const SnowEngine& snow, const std::vector<uint8_t>& text_mask) const {
    int cx = centerCol();
    int best_col = -1;
    float best_score = 1e9f;

    int clean_h = config_.shoveler.clean_height;
    float thresh = config_.shoveler.snow_threshold;

    for (int c = 0; c < cols_; ++c) {
        float amount = snow.columnSnowInBottom(c, clean_h, text_mask);
        if (amount < thresh) continue;

        float dist = std::abs(static_cast<float>(c - cx));
        float dir_bonus = ((c - cx) * facing_ >= 0) ? -1.5f : 0.0f;
        float depth_bonus = -std::min(amount, 20.0f) * 0.15f;
        float score = dist + dir_bonus + depth_bonus;
        if (score < best_score) {
            best_score = score;
            best_col = c;
        }
    }

    return best_col;
}

void Shoveler::triggerAngry(bool severe_avalanche) {
    state_ = State::Angry;
    severe_rage_ = severe_avalanche;
    angry_timer_ = config_.shoveler.angry_duration * (severe_avalanche ? 1.25f : 1.0f);
    gesture_anim_ = 0.0f;
    avalanche_accum_ = 0.0f;
    head_flake_annoyance_ = 0.0f;
    scoops_since_rant_ = 0;

    if (!config_.shoveler.exclamations.empty()) {
        size_t i = static_cast<size_t>(rng_() % config_.shoveler.exclamations.size());
        current_exclamation_ = config_.shoveler.exclamations[i];
    } else {
        current_exclamation_ = "?!";
    }
}

void Shoveler::spawnThrownSnow(int row, int col, int dir) {
    if (!config_.shoveler.throw_snow) return;

    int count = 3 + static_cast<int>(rng_() % 3);
    for (int i = 0; i < count; ++i) {
        ThrownParticle p;
        p.x = static_cast<float>(col) + randRange(-0.4f, 0.4f);
        p.y = static_cast<float>(row) - randRange(0.0f, 0.8f);
        p.vx = static_cast<float>(dir) * randRange(4.5f, 11.0f);
        p.vy = randRange(-12.5f, -7.5f);
        p.life = randRange(0.45f, 0.85f);
        p.symbol_idx = static_cast<size_t>(rng_() % 3);
        particles_.push_back(p);
    }
}

void Shoveler::updateParticles(float dt) {
    constexpr float kGravity = 26.0f;
    size_t write_idx = 0;
    for (size_t i = 0; i < particles_.size(); ++i) {
        auto p = particles_[i];
        p.life -= dt;
        p.vy += kGravity * dt;
        p.x += p.vx * dt;
        p.y += p.vy * dt;

        if (p.life > 0.0f && p.y >= 0.0f && p.y < static_cast<float>(rows_) &&
            p.x >= 0.0f && p.x < static_cast<float>(cols_)) {
            particles_[write_idx++] = p;
        }
    }
    particles_.resize(write_idx);
}

void Shoveler::update(float dt, SnowEngine& snow, const std::vector<uint8_t>& text_mask) {
    if (!config_.shoveler.enabled || rows_ < kMinRows || cols_ < kMinCols) {
        particles_.clear();
        return;
    }

    dt = std::clamp(dt, 0.0f, 0.1f);
    updateParticles(dt);

    int cx = centerCol();

    // Strict cooldown: only counts down while NOT angry, and strictly blocks re-entering Angry
    if (state_ != State::Angry) {
        if (angry_cooldown_ > 0.0f) {
            angry_cooldown_ = std::max(0.0f, angry_cooldown_ - dt);
            avalanche_accum_ = 0.0f;
            head_flake_annoyance_ = 0.0f;
        } else {
            // Only detect a significant snow layer falling locally above the shoveler
            float local_falling = snow.fallingSnowVolume(cx - 5, cx + 5);
            avalanche_accum_ = avalanche_accum_ * std::max(0.0f, 1.0f - dt * 3.0f) + local_falling;

            int head_hits = snow.countFlakesInRect(rows_ - kSpriteRows - 1, rows_ - kSpriteRows + 1, cx - 1, cx + 1);
            if (head_hits > 0) {
                head_flake_annoyance_ += static_cast<float>(head_hits) * dt * 1.2f;
            } else {
                head_flake_annoyance_ = std::max(0.0f, head_flake_annoyance_ - dt * 0.45f);
            }

            if (avalanche_accum_ >= config_.shoveler.avalanche_trigger) {
                triggerAngry(true);
            } else if (head_flake_annoyance_ >= 3.0f) {
                triggerAngry(false);
            }
        }
    }

    int min_x = kEdgeMargin;
    int max_x = std::max(kEdgeMargin, cols_ - 1 - kEdgeMargin);

    switch (state_) {
        case State::Angry: {
            float speed_mult = severe_rage_ ? 1.3f : 1.0f;
            gesture_anim_ += dt * config_.shoveler.gesture_speed * speed_mult;
            angry_timer_ -= dt;

            if (angry_timer_ <= 0.0f) {
                state_ = State::Idle;
                severe_rage_ = false;
                // Start strict cooldown AFTER rage finishes so he always works cleanly
                angry_cooldown_ = config_.shoveler.angry_cooldown;
                avalanche_accum_ = 0.0f;
                head_flake_annoyance_ = 0.0f;
                scoops_since_rant_ = 0;
            }
            break;
        }

        case State::Idle: {
            target_col_ = findNearestSnowColumn(snow, text_mask);
            if (target_col_ >= 0) {
                state_ = State::Walking;
            }
            break;
        }

        case State::Walking: {
            if (target_col_ < 0 ||
                snow.columnSnowInBottom(target_col_, config_.shoveler.clean_height, text_mask) <
                    config_.shoveler.snow_threshold * 0.5f) {
                target_col_ = findNearestSnowColumn(snow, text_mask);
                if (target_col_ < 0) {
                    state_ = State::Idle;
                    break;
                }
            }

            // Stand ~4 columns from target so the pointed spade reaches right into the drift
            int desired_side = (target_col_ >= cx) ? -4 : 4;
            float stand_x = std::clamp(static_cast<float>(target_col_ + desired_side),
                                       static_cast<float>(min_x),
                                       static_cast<float>(max_x));

            float dx = stand_x - x_;
            if (std::abs(dx) <= 0.6f) {
                x_ = stand_x;
                facing_ = (target_col_ >= centerCol()) ? 1 : -1;
                state_ = State::Shoveling;
                shovel_phase_ = 0.0f;
                scoop_done_this_cycle_ = false;
            } else {
                facing_ = (dx > 0.0f) ? 1 : -1;
                float step = config_.shoveler.walk_speed * dt;
                x_ += (dx > 0.0f ? std::min(dx, step) : std::max(dx, -step));
                x_ = std::clamp(x_, static_cast<float>(min_x), static_cast<float>(max_x));
                walk_anim_ += dt * config_.shoveler.walk_speed * 0.9f;
            }
            break;
        }

        case State::Shoveling: {
            shovel_phase_ += dt * config_.shoveler.shovel_speed;

            if (!scoop_done_this_cycle_ && shovel_phase_ >= 0.42f) {
                scoop_done_this_cycle_ = true;

                int clean_h = config_.shoveler.clean_height;
                float scoop = config_.shoveler.scoop_amount;
                int spade_c = std::clamp(centerCol() + facing_ * 4, 0, cols_ - 1);

                float removed = 0.0f;
                // Scoop target column first, then spade-reach columns (3..5 cols ahead) and underfoot
                if (target_col_ >= 0 && std::abs(target_col_ - centerCol()) <= 6) {
                    removed += snow.scoopBottomSnow(target_col_, clean_h, scoop, text_mask);
                }
                const int offsets[] = {4, 5, 3, 2, 1, 0};
                for (int off : offsets) {
                    if (removed >= scoop * 0.95f) break;
                    int c = centerCol() + facing_ * off;
                    if (c >= 0 && c < cols_) {
                        removed += snow.scoopBottomSnow(c, clean_h, scoop - removed, text_mask);
                    }
                }

                if (removed > 0.05f) {
                    spawnThrownSnow(rows_ - 3, spade_c, facing_);
                    ++scoops_since_rant_;
                }
            }

            if (shovel_phase_ >= 1.0f) {
                shovel_phase_ = 0.0f;
                scoop_done_this_cycle_ = false;

                // Only rant if strict cooldown has fully expired and he has done real work
                if (scoops_since_rant_ >= 6 && angry_cooldown_ <= 0.0f &&
                    config_.shoveler.rant_chance > 0.0f &&
                    randRange(0.0f, 1.0f) < config_.shoveler.rant_chance) {
                    triggerAngry(false);
                    break;
                }

                // Keep shoveling while snow remains in spade reach
                int clean_h = config_.shoveler.clean_height;
                float remaining_here = 0.0f;
                for (int dc = 0; dc <= 5; ++dc) {
                    int c = centerCol() + facing_ * dc;
                    if (c >= 0 && c < cols_) {
                        remaining_here += snow.columnSnowInBottom(c, clean_h, text_mask);
                    }
                }
                if (remaining_here < config_.shoveler.snow_threshold) {
                    state_ = State::Idle;
                }
            }
            break;
        }
    }
}

std::vector<SubpixelCell> Shoveler::buildSubpixelSprite() const {
    if (!config_.shoveler.enabled || rows_ < kMinRows || cols_ < kMinCols) {
        return {};
    }

    int top_row = rows_ - kSpriteRows;
    int cx = centerCol();
    PixelCanvas cv(rows_, cols_, top_row, cx, facing_);

    const RgbColor pom{245, 248, 255};
    const RgbColor hat = config_.shoveler.hat_color;
    const RgbColor skin{244, 194, 159};
    const RgbColor angry_skin{255, 148, 134};
    const RgbColor eye{26, 28, 40};
    const RgbColor jacket = config_.shoveler.color;
    const RgbColor jacket_dark = shadeColor(jacket, 0.78f);
    const RgbColor glove{92, 60, 44};
    const RgbColor pants = config_.shoveler.pants_color;
    const RgbColor boots{38, 42, 54};
    const RgbColor wood = config_.shoveler.handle_color;
    const RgbColor wood_grip = shadeColor(wood, 0.78f);
    const RgbColor steel = config_.shoveler.shovel_color;
    const RgbColor steel_tip = shadeColor(steel, 0.70f);
    const RgbColor snow_col = config_.snow_caps.color;

    // Draw standard head (4 subpixels tall: py = y0..y0+3)
    auto drawHead = [&](int hx, int y0, bool flushed) {
        RgbColor face = flushed ? angry_skin : skin;
        cv.px(hx, y0 + 0, pom);
        cv.px(hx - 1, y0 + 1, hat);
        cv.px(hx + 0, y0 + 1, hat);
        cv.px(hx + 1, y0 + 1, hat);
        cv.px(hx - 1, y0 + 2, face);
        cv.px(hx + 0, y0 + 2, face);
        cv.px(hx + 1, y0 + 2, eye);
        cv.px(hx - 1, y0 + 3, face);
        cv.px(hx + 0, y0 + 3, face);
        cv.px(hx + 1, y0 + 3, face);
    };

    // Draw standard torso (py = y0..y0+2)
    auto drawTorso = [&](int tx, int y0) {
        for (int dy = 0; dy < 3; ++dy) {
            cv.px(tx - 1, y0 + dy, jacket);
            cv.px(tx + 0, y0 + dy, (dy == 1) ? jacket_dark : jacket);
            cv.px(tx + 1, y0 + dy, jacket);
        }
    };

    // Draw standing legs & boots (py = y0..y0+2)
    auto drawStandingLegs = [&](int lx, int y0) {
        cv.px(lx - 1, y0 + 0, pants);
        cv.px(lx + 0, y0 + 0, pants);
        cv.px(lx + 1, y0 + 0, pants);
        cv.px(lx - 1, y0 + 1, pants);
        cv.px(lx + 1, y0 + 1, pants);
        cv.px(lx - 2, y0 + 2, boots);
        cv.px(lx - 1, y0 + 2, boots);
        cv.px(lx + 1, y0 + 2, boots);
        cv.px(lx + 2, y0 + 2, boots);
    };

    // Draw classic pointed spade standing vertically at column sx (tip at py = bottom_py)
    auto drawVerticalSpade = [&](int sx, int bottom_py, bool raw_coords) {
        auto put = [&](int x, int y, const RgbColor& col) {
            if (raw_coords) cv.rawPx(x, y, col);
            else cv.px(x, y, col);
        };
        // Wooden T-handle + long shaft
        put(sx - 1, bottom_py - 7, wood_grip);
        put(sx + 0, bottom_py - 7, wood_grip);
        put(sx + 1, bottom_py - 7, wood_grip);
        for (int y = bottom_py - 6; y <= bottom_py - 3; ++y) {
            put(sx, y, wood);
        }
        // Pointed spade blade: wide shoulders -> tapered middle -> sharp tip
        put(sx - 1, bottom_py - 2, steel);
        put(sx + 0, bottom_py - 2, steel);
        put(sx + 1, bottom_py - 2, steel);
        put(sx - 1, bottom_py - 1, steel);
        put(sx + 0, bottom_py - 1, steel);
        put(sx + 1, bottom_py - 1, steel);
        put(sx + 0, bottom_py - 0, steel_tip);
    };

    switch (state_) {
        case State::Idle: {
            drawHead(0, 0, false);
            drawTorso(0, 4);
            // Left arm at side, right arm resting on spade shaft
            cv.px(-2, 5, jacket);
            cv.px(-2, 6, glove);
            cv.px(2, 5, jacket);
            cv.px(3, 5, glove);
            drawStandingLegs(0, 7);
            // Pointed spade standing vertically next to hand
            drawVerticalSpade(4, 9, false);
            break;
        }

        case State::Walking: {
            int frame = static_cast<int>(walk_anim_) & 1;
            drawHead(0, 0, false);
            drawTorso(0, 4);

            // Both arms holding spade handle diagonally in front
            cv.px(-2, 5, jacket);
            cv.px(2, 5, jacket);
            cv.px(2, 6, glove);
            cv.px(1, 5, glove);

            // Animated walking legs
            cv.px(-1, 7, pants);
            cv.px(0, 7, pants);
            cv.px(1, 7, pants);
            if (frame == 0) {
                cv.px(-2, 8, pants);
                cv.px(1, 8, pants);
                cv.px(-2, 9, boots);
                cv.px(-1, 9, boots);
                cv.px(1, 9, boots);
                cv.px(2, 9, boots);
            } else {
                cv.px(0, 8, pants);
                cv.px(1, 8, pants);
                cv.px(-1, 9, boots);
                cv.px(0, 9, boots);
                cv.px(1, 9, boots);
            }

            // Diagonal pointed spade carried forward
            cv.px(0, 4, wood_grip);
            cv.px(1, 4, wood);
            cv.px(2, 5, wood);
            cv.px(3, 6, wood);
            cv.px(4, 7, wood);
            // Angled pointed spade blade
            cv.px(3, 8, steel);
            cv.px(4, 8, steel);
            cv.px(5, 8, steel);
            cv.px(4, 9, steel);
            cv.px(5, 9, steel_tip);
            cv.px(6, 9, steel_tip);
            break;
        }

        case State::Shoveling: {
            if (shovel_phase_ < 0.35f) {
                // Phase 0: Lean forward and plunge pointed spade into snow drift
                drawHead(1, 0, false);
                drawTorso(0, 4);
                cv.px(2, 4, jacket);
                cv.px(2, 5, glove);
                cv.px(3, 6, glove);
                drawStandingLegs(0, 7);

                // Angled shaft into drift
                cv.px(1, 3, wood_grip);
                cv.px(2, 4, wood);
                cv.px(3, 5, wood);
                cv.px(4, 6, wood);
                // Pointed spade blade plunging down
                cv.px(3, 7, steel);
                cv.px(4, 7, steel);
                cv.px(5, 7, steel);
                cv.px(4, 8, steel);
                cv.px(5, 8, steel);
                cv.px(5, 9, steel_tip);
            } else if (shovel_phase_ < 0.70f) {
                // Phase 1: Lift pointed spade loaded with a mound of snow
                drawHead(0, 0, false);
                drawTorso(0, 4);
                cv.px(1, 5, glove);
                cv.px(2, 5, jacket);
                cv.px(3, 6, glove);
                drawStandingLegs(0, 7);

                // Horizontal spade shaft
                cv.px(0, 6, wood_grip);
                cv.px(1, 6, wood);
                cv.px(2, 6, wood);
                cv.px(3, 6, wood);
                // Horizontal pointed spade blade
                cv.px(4, 6, steel);
                cv.px(5, 6, steel);
                cv.px(6, 6, steel_tip);
                cv.px(4, 7, steel);
                cv.px(5, 7, steel_tip);
                // Heap of white snow resting on the blade
                cv.px(4, 5, snow_col);
                cv.px(5, 5, snow_col);
                cv.px(6, 5, snow_col);
                cv.px(5, 4, snow_col);
            } else {
                // Phase 2: Heave pointed spade upward to fling snow!
                drawHead(0, 0, false);
                drawTorso(0, 4);
                cv.px(2, 4, jacket);
                cv.px(2, 3, glove);
                cv.px(1, 4, glove);
                drawStandingLegs(0, 7);

                // Raised shaft
                cv.px(1, 5, wood_grip);
                cv.px(2, 4, wood);
                cv.px(3, 3, wood);
                cv.px(4, 2, wood);
                // Pointed spade blade swung high
                cv.px(4, 1, steel);
                cv.px(5, 1, steel);
                cv.px(5, 2, steel);
                cv.px(6, 1, steel_tip);
            }
            break;
        }

        case State::Angry: {
            int frame = static_cast<int>(gesture_anim_) % 4;
            // Bounce up by 1 subpixel on odd frames in rage!
            int y_off = (frame == 1 || frame == 3) ? -1 : 0;
            RgbColor face = severe_rage_ ? angry_skin : skin;

            // Draw front-facing angry head (both eyes visible!)
            auto drawAngryHead = [&](int y0) {
                if (y0 >= 0) cv.rawPx(0, y0, pom);
                cv.rawPx(-1, y0 + 1, hat);
                cv.rawPx(0, y0 + 1, hat);
                cv.rawPx(1, y0 + 1, hat);
                cv.rawPx(-1, y0 + 2, eye);
                cv.rawPx(0, y0 + 2, face);
                cv.rawPx(1, y0 + 2, eye);
                cv.rawPx(-1, y0 + 3, face);
                cv.rawPx(0, y0 + 3, face);
                cv.rawPx(1, y0 + 3, face);
            };

            auto drawAngryTorsoAndLegs = [&](int y0, bool stomping) {
                for (int dy = 0; dy < 3; ++dy) {
                    cv.rawPx(-1, y0 + 4 + dy, jacket);
                    cv.rawPx(0, y0 + 4 + dy, (dy == 1) ? jacket_dark : jacket);
                    cv.rawPx(1, y0 + 4 + dy, jacket);
                }
                cv.rawPx(-1, y0 + 7, pants);
                cv.rawPx(0, y0 + 7, pants);
                cv.rawPx(1, y0 + 7, pants);
                if (stomping) {
                    cv.rawPx(-1, y0 + 8, pants);
                    cv.rawPx(1, y0 + 8, pants);
                    cv.rawPx(-2, y0 + 9, boots);
                    cv.rawPx(-1, y0 + 9, boots);
                    cv.rawPx(1, y0 + 9, boots);
                    cv.rawPx(2, y0 + 9, boots);
                } else {
                    cv.rawPx(-1, y0 + 8, pants);
                    cv.rawPx(1, y0 + 8, pants);
                    cv.rawPx(-1, y0 + 9, boots);
                    cv.rawPx(1, y0 + 9, boots);
                }
            };

            drawAngryHead(std::max(0, 0 + y_off));
            drawAngryTorsoAndLegs(y_off, (frame & 1) == 0);

            if (frame == 0) {
                // Both arms thrown high into the sky, spade planted on the right
                cv.rawPx(-2, 4, jacket);
                cv.rawPx(-2, 3, jacket);
                cv.rawPx(-2, 2, glove);
                cv.rawPx(2, 4, jacket);
                cv.rawPx(2, 3, jacket);
                cv.rawPx(2, 2, glove);
                drawVerticalSpade(4, 9, true);
            } else if (frame == 1) {
                // Shaking pointed spade overhead to the right!
                cv.rawPx(-2, 3, jacket);
                cv.rawPx(-2, 2, glove);
                cv.rawPx(2, 3, jacket);
                cv.rawPx(2, 2, glove);
                // Raised spade
                cv.rawPx(2, 4, wood_grip);
                cv.rawPx(3, 3, wood);
                cv.rawPx(3, 2, wood);
                cv.rawPx(4, 1, steel);
                cv.rawPx(5, 1, steel);
                cv.rawPx(4, 0, steel);
                cv.rawPx(5, 0, steel_tip);
            } else if (frame == 2) {
                // Waving arms wide indignantly, spade planted on the left
                cv.rawPx(-2, 4, jacket);
                cv.rawPx(-3, 3, glove);
                cv.rawPx(2, 4, jacket);
                cv.rawPx(3, 3, glove);
                drawVerticalSpade(-4, 9, true);
            } else {
                // Shaking pointed spade overhead to the left!
                cv.rawPx(2, 3, jacket);
                cv.rawPx(2, 2, glove);
                cv.rawPx(-2, 3, jacket);
                cv.rawPx(-2, 2, glove);
                // Raised spade left
                cv.rawPx(-2, 4, wood_grip);
                cv.rawPx(-3, 3, wood);
                cv.rawPx(-3, 2, wood);
                cv.rawPx(-4, 1, steel);
                cv.rawPx(-5, 1, steel);
                cv.rawPx(-4, 0, steel);
                cv.rawPx(-5, 0, steel_tip);
            }
            break;
        }
    }

    return cv.finish();
}

std::vector<TextLabelCell> Shoveler::buildExclamation() const {
    std::vector<TextLabelCell> labels;
    if (!config_.shoveler.enabled || state_ != State::Angry || rows_ < kMinRows || cols_ < kMinCols) {
        return labels;
    }
    if (current_exclamation_.empty()) return labels;

    int speech_r = rows_ - kSpriteRows - 1;
    if (speech_r < 0) return labels;

    int frame = static_cast<int>(gesture_anim_) % 4;
    if (severe_rage_ && (frame & 1) && speech_r > 0) {
        --speech_r;
    }

    auto glyphs = splitUtf8Chars(current_exclamation_);
    int len = static_cast<int>(glyphs.size());
    int start_c = std::clamp(centerCol() - len / 2, 0, std::max(0, cols_ - len));

    for (int i = 0; i < len; ++i) {
        labels.push_back({
            speech_r,
            start_c + i,
            glyphs[static_cast<size_t>(i)],
            config_.shoveler.angry_color,
            true
        });
    }
    return labels;
}

} // namespace snowterm
