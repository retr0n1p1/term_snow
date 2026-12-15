#include "renderer.hpp"
#include "terminal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <unistd.h>

namespace snowterm {

namespace {

bool detectTrueColorSupport() {
    if (const char* ct = std::getenv("COLORTERM")) {
        std::string s(ct);
        if (s.find("truecolor") != std::string::npos || s.find("24bit") != std::string::npos) {
            return true;
        }
    }
    if (const char* tp = std::getenv("TERM_PROGRAM")) {
        if (std::string(tp) == "Apple_Terminal") {
            return false;
        }
    }
    return true;
}

uint8_t rgbToAnsi256(uint8_t r, uint8_t g, uint8_t b) {
    static constexpr int kLevels[6] = {0, 95, 135, 175, 215, 255};

    auto nearestCubeIdx = [](int v) -> int {
        int best = 0;
        int best_dist = std::abs(v - kLevels[0]);
        for (int i = 1; i < 6; ++i) {
            int d = std::abs(v - kLevels[i]);
            if (d < best_dist) {
                best_dist = d;
                best = i;
            }
        }
        return best;
    };

    int ri = nearestCubeIdx(r);
    int gi = nearestCubeIdx(g);
    int bi = nearestCubeIdx(b);
    int cr = kLevels[ri], cg = kLevels[gi], cb = kLevels[bi];
    int cube_dist = (r - cr) * (r - cr) + (g - cg) * (g - cg) + (b - cb) * (b - cb);
    uint8_t cube_code = static_cast<uint8_t>(16 + 36 * ri + 6 * gi + bi);

    // Compare against 24-step grayscale ramp (indices 232..255, values 8..238)
    int avg = (static_cast<int>(r) + static_cast<int>(g) + static_cast<int>(b)) / 3;
    int gray_idx = std::clamp((avg - 8 + 5) / 10, 0, 23);
    int gv = 8 + gray_idx * 10;
    int gray_dist = (r - gv) * (r - gv) + (g - gv) * (g - gv) + (b - gv) * (b - gv);
    uint8_t gray_code = static_cast<uint8_t>(232 + gray_idx);

    return (gray_dist < cube_dist) ? gray_code : cube_code;
}

} // namespace

Renderer::Renderer(int rows, int cols, const Config& config)
    : rows_(std::max(1, rows)),
      cols_(std::max(1, cols)),
      config_(config),
      prev_frame_(static_cast<size_t>(rows_ * cols_)),
      curr_frame_(static_cast<size_t>(rows_ * cols_)),
      text_cells_(static_cast<size_t>(rows_ * cols_), 0),
      use_truecolor_(detectTrueColorSupport()) {
    out_buf_.reserve(static_cast<size_t>(rows_ * cols_ * 16));
}

void Renderer::resize(int rows, int cols) {
    rows_ = std::max(1, rows);
    cols_ = std::max(1, cols);
    prev_frame_.assign(static_cast<size_t>(rows_ * cols_), RenderedCell{});
    curr_frame_.assign(static_cast<size_t>(rows_ * cols_), RenderedCell{});
    text_cells_.assign(static_cast<size_t>(rows_ * cols_), 0);
    force_full_ = true;
}

void Renderer::appendCursorPos(std::string& buf, int row, int col) const {
    buf += "\x1b[";
    buf += std::to_string(row + 1);
    buf.push_back(';');
    buf += std::to_string(col + 1);
    buf.push_back('H');
}

void Renderer::appendSgr(std::string& buf, const CellStyle& style) const {
    buf += "\x1b[0";

    if (style.bold) buf += ";1";
    if (style.italic) buf += ";3";
    if (style.underline == VTERM_UNDERLINE_SINGLE) {
        buf += ";4";
    } else if (style.underline == VTERM_UNDERLINE_DOUBLE) {
        buf += ";21";
    } else if (style.underline == VTERM_UNDERLINE_CURLY) {
        buf += ";4:3";
    }
    if (style.blink) buf += ";5";
    if (style.reverse) buf += ";7";
    if (style.conceal) buf += ";8";
    if (style.strike) buf += ";9";

    switch (style.fg.kind) {
        case TermColor::Kind::Default:
            break;
        case TermColor::Kind::Indexed:
            buf += ";38;5;";
            buf += std::to_string(style.fg.idx);
            break;
        case TermColor::Kind::Rgb:
            if (use_truecolor_) {
                buf += ";38;2;";
                buf += std::to_string(style.fg.r);
                buf.push_back(';');
                buf += std::to_string(style.fg.g);
                buf.push_back(';');
                buf += std::to_string(style.fg.b);
            } else {
                buf += ";38;5;";
                buf += std::to_string(rgbToAnsi256(style.fg.r, style.fg.g, style.fg.b));
            }
            break;
    }

    switch (style.bg.kind) {
        case TermColor::Kind::Default:
            break;
        case TermColor::Kind::Indexed:
            buf += ";48;5;";
            buf += std::to_string(style.bg.idx);
            break;
        case TermColor::Kind::Rgb:
            if (use_truecolor_) {
                buf += ";48;2;";
                buf += std::to_string(style.bg.r);
                buf.push_back(';');
                buf += std::to_string(style.bg.g);
                buf.push_back(';');
                buf += std::to_string(style.bg.b);
            } else {
                buf += ";48;5;";
                buf += std::to_string(rgbToAnsi256(style.bg.r, style.bg.g, style.bg.b));
            }
            break;
    }

    buf.push_back('m');
}

void Renderer::appendMouseMode(std::string& buf, int mode) const {
    // Reset mouse tracking modes first
    buf += "\x1b[?1000l\x1b[?1002l\x1b[?1003l\x1b[?1006l";
    switch (mode) {
        case VTERM_PROP_MOUSE_CLICK:
            buf += "\x1b[?1000h\x1b[?1006h";
            break;
        case VTERM_PROP_MOUSE_DRAG:
            buf += "\x1b[?1002h\x1b[?1006h";
            break;
        case VTERM_PROP_MOUSE_MOVE:
            buf += "\x1b[?1003h\x1b[?1006h";
            break;
        default:
            break;
    }
}

void Renderer::render(VTermScreenWrapper& vterm, const SnowEngine& snow, const Shoveler& shoveler) {
    out_buf_.clear();

    // Handle terminal state transitions before starting frame
    bool now_alt = false;
    if (vterm.consumeAltScreenChanged(now_alt)) {
        if (now_alt) {
            out_buf_ += "\x1b[?1049h\x1b[2J";
        } else {
            out_buf_ += "\x1b[?1049l";
        }
        force_full_ = true;
    }

    int mouse_mode = VTERM_PROP_MOUSE_NONE;
    if (vterm.consumeMouseModeChanged(mouse_mode)) {
        appendMouseMode(out_buf_, mouse_mode);
    }

    std::string title;
    if (vterm.consumeTitleChanged(title)) {
        out_buf_ += "\x1b]0;";
        out_buf_ += title;
        out_buf_.push_back('\x07');
    }

    if (vterm.consumeBell()) {
        out_buf_.push_back('\x07');
    }

    const bool alt_screen = vterm.isAltScreen();

    std::fill(text_cells_.begin(), text_cells_.end(), 0);

    // Build composite frame: base terminal cells + snow caps + falling flakes (when not in altscreen)
    for (int r = 0; r < rows_; ++r) {
        for (int c = 0; c < cols_; ++c) {
            size_t i = static_cast<size_t>(r * cols_ + c);
            ScreenCell sc = vterm.getCell(r, c);

            if (sc.is_text || sc.is_continuation || sc.style.reverse) {
                text_cells_[i] = 1;
            }

            RenderedCell rc;
            rc.utf8 = std::move(sc.utf8);
            rc.width = sc.width;
            rc.is_continuation = sc.is_continuation;
            rc.style = sc.style;

            if (!alt_screen && !sc.is_text && !sc.is_continuation) {
                int level = snow.snowLevel(r, c);
                if (level > 0) {
                    rc.utf8 = SnowEngine::levelGlyph(level);
                    rc.width = 1;
                    rc.style = CellStyle{};
                    rc.style.bg = sc.style.bg; // preserve underlying background
                    rc.style.fg.kind = TermColor::Kind::Rgb;
                    rc.style.fg.r = config_.snow_caps.color.r;
                    rc.style.fg.g = config_.snow_caps.color.g;
                    rc.style.fg.b = config_.snow_caps.color.b;
                }
            }

            curr_frame_[i] = std::move(rc);

            // Handle wide character trailing continuation cell
            if (sc.width == 2 && c + 1 < cols_) {
                size_t next_i = static_cast<size_t>(r * cols_ + c + 1);
                RenderedCell cont;
                cont.utf8.clear();
                cont.width = 0;
                cont.is_continuation = true;
                cont.style = sc.style;
                curr_frame_[next_i] = std::move(cont);
                text_cells_[next_i] = 1;
                ++c;
            }
        }
    }

    // Overlay falling snowflakes onto empty cells (behind text and snow caps)
    if (!alt_screen) {
        for (const auto& flake : snow.flakes()) {
            int r = static_cast<int>(std::floor(flake.y));
            int c = static_cast<int>(std::floor(flake.x));
            if (r < 0 || r >= rows_ || c < 0 || c >= cols_) continue;

            if (snow.snowLevel(r, c) > 0) continue;

            size_t i = static_cast<size_t>(r * cols_ + c);
            auto& cell = curr_frame_[i];
            if (cell.is_continuation) continue;

            // Only draw flake on non-reversed whitespace cells
            if (cell.utf8 == " " && !cell.style.reverse) {
                TermColor saved_bg = cell.style.bg;
                cell.utf8 = snow.flakeSymbol(flake.symbol_idx);
                cell.width = 1;
                cell.style = CellStyle{};
                cell.style.bg = saved_bg;
                cell.style.fg.kind = TermColor::Kind::Rgb;
                cell.style.fg.r = config_.flakes.color.r;
                cell.style.fg.g = config_.flakes.color.g;
                cell.style.fg.b = config_.flakes.color.b;
            }
        }

        // Overlay snow particles tossed by the shoveler
        if (shoveler.isEnabled()) {
            for (const auto& p : shoveler.thrownParticles()) {
                int r = static_cast<int>(std::floor(p.y));
                int c = static_cast<int>(std::floor(p.x));
                if (r < 0 || r >= rows_ || c < 0 || c >= cols_) continue;

                size_t i = static_cast<size_t>(r * cols_ + c);
                if (text_cells_[i]) continue;

                auto& cell = curr_frame_[i];
                TermColor saved_bg = cell.style.bg;
                cell.utf8 = snow.flakeSymbol(p.symbol_idx);
                cell.width = 1;
                cell.style = CellStyle{};
                cell.style.bg = saved_bg;
                cell.style.fg.kind = TermColor::Kind::Rgb;
                cell.style.fg.r = config_.snow_caps.color.r;
                cell.style.fg.g = config_.snow_caps.color.g;
                cell.style.fg.b = config_.snow_caps.color.b;
            }

            // Overlay the subpixel half-block shoveler sprite (never overwrites terminal text)
            for (const auto& sp : shoveler.buildSubpixelSprite()) {
                if (sp.row < 0 || sp.row >= rows_ || sp.col < 0 || sp.col >= cols_) continue;
                size_t i = static_cast<size_t>(sp.row * cols_ + sp.col);
                if (text_cells_[i]) continue;

                auto& cell = curr_frame_[i];
                TermColor saved_bg = cell.style.bg;
                cell.width = 1;
                cell.is_continuation = false;
                cell.style = CellStyle{};
                cell.style.bg = saved_bg;

                if (sp.has_top && sp.has_bottom) {
                    if (sp.top_color == sp.bottom_color) {
                        cell.utf8 = "\xE2\x96\x88"; // █
                        cell.style.fg.kind = TermColor::Kind::Rgb;
                        cell.style.fg.r = sp.top_color.r;
                        cell.style.fg.g = sp.top_color.g;
                        cell.style.fg.b = sp.top_color.b;
                    } else {
                        cell.utf8 = "\xE2\x96\x80"; // ▀ (fg = top, bg = bottom)
                        cell.style.fg.kind = TermColor::Kind::Rgb;
                        cell.style.fg.r = sp.top_color.r;
                        cell.style.fg.g = sp.top_color.g;
                        cell.style.fg.b = sp.top_color.b;
                        cell.style.bg.kind = TermColor::Kind::Rgb;
                        cell.style.bg.r = sp.bottom_color.r;
                        cell.style.bg.g = sp.bottom_color.g;
                        cell.style.bg.b = sp.bottom_color.b;
                    }
                } else if (sp.has_top) {
                    cell.utf8 = "\xE2\x96\x80"; // ▀ (bottom transparent)
                    cell.style.fg.kind = TermColor::Kind::Rgb;
                    cell.style.fg.r = sp.top_color.r;
                    cell.style.fg.g = sp.top_color.g;
                    cell.style.fg.b = sp.top_color.b;
                } else if (sp.has_bottom) {
                    cell.utf8 = "\xE2\x96\x84"; // ▄ (top transparent)
                    cell.style.fg.kind = TermColor::Kind::Rgb;
                    cell.style.fg.r = sp.bottom_color.r;
                    cell.style.fg.g = sp.bottom_color.g;
                    cell.style.fg.b = sp.bottom_color.b;
                }
            }

            // Overlay angry exclamation bubble above head
            for (const auto& lbl : shoveler.buildExclamation()) {
                if (lbl.row < 0 || lbl.row >= rows_ || lbl.col < 0 || lbl.col >= cols_) continue;
                size_t i = static_cast<size_t>(lbl.row * cols_ + lbl.col);
                if (text_cells_[i]) continue;

                auto& cell = curr_frame_[i];
                TermColor saved_bg = cell.style.bg;
                cell.utf8 = lbl.utf8;
                cell.width = 1;
                cell.is_continuation = false;
                cell.style = CellStyle{};
                cell.style.bg = saved_bg;
                cell.style.bold = lbl.bold ? 1 : 0;
                cell.style.fg.kind = TermColor::Kind::Rgb;
                cell.style.fg.r = lbl.color.r;
                cell.style.fg.g = lbl.color.g;
                cell.style.fg.b = lbl.color.b;
            }
        }
    }

    // Begin Synchronized Output frame
    out_buf_ += "\x1b[?2026h";
    out_buf_ += "\x1b[?25l";

    CellStyle active_style{};
    bool style_valid = false;
    int cur_r = -1;
    int cur_c = -1;

    for (int r = 0; r < rows_; ++r) {
        for (int c = 0; c < cols_; ++c) {
            size_t i = static_cast<size_t>(r * cols_ + c);
            const auto& cell = curr_frame_[i];
            const auto& prev = prev_frame_[i];

            if (cell.is_continuation) {
                continue;
            }

            bool dirty = force_full_ || (cell != prev);
            // If this cell used to be covered by a wide char or now becomes one, redraw next cell too
            if (!dirty && cell.width == 2 && c + 1 < cols_) {
                dirty = (curr_frame_[i + 1] != prev_frame_[i + 1]);
            }
            if (!dirty) {
                continue;
            }

            if (cur_r != r || cur_c != c) {
                appendCursorPos(out_buf_, r, c);
                cur_r = r;
                cur_c = c;
            }

            if (!style_valid || cell.style != active_style) {
                appendSgr(out_buf_, cell.style);
                active_style = cell.style;
                style_valid = true;
            }

            out_buf_ += cell.utf8;
            cur_c += cell.width;
        }
    }

    // Reset attributes and restore cursor shape, position, and visibility
    out_buf_ += "\x1b[0m";

    const auto& cursor = vterm.cursor();
    if (cursor.shape != last_cursor_shape_) {
        switch (cursor.shape) {
            case VTERM_PROP_CURSORSHAPE_UNDERLINE:
                out_buf_ += "\x1b[4 q";
                break;
            case VTERM_PROP_CURSORSHAPE_BAR_LEFT:
                out_buf_ += "\x1b[6 q";
                break;
            case VTERM_PROP_CURSORSHAPE_BLOCK:
            default:
                out_buf_ += "\x1b[2 q";
                break;
        }
        last_cursor_shape_ = cursor.shape;
    }

    int target_row = std::clamp(cursor.row, 0, rows_ - 1);
    int target_col = std::clamp(cursor.col, 0, cols_ - 1);
    appendCursorPos(out_buf_, target_row, target_col);

    if (cursor.visible) {
        out_buf_ += "\x1b[?25h";
    } else {
        out_buf_ += "\x1b[?25l";
    }

    // End Synchronized Output frame
    out_buf_ += "\x1b[?2026l";

    Terminal::writeAll(STDOUT_FILENO, out_buf_.data(), out_buf_.size());

    prev_frame_.swap(curr_frame_);
    force_full_ = false;
}

} // namespace snowterm
