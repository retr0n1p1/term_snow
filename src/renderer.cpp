#include "renderer.hpp"
#include "terminal.hpp"

#include <algorithm>
#include <cmath>
#include <unistd.h>

namespace snowterm {

Renderer::Renderer(int rows, int cols, const Config& config)
    : rows_(std::max(1, rows)),
      cols_(std::max(1, cols)),
      config_(config),
      prev_frame_(static_cast<size_t>(rows_ * cols_)),
      curr_frame_(static_cast<size_t>(rows_ * cols_)) {
    out_buf_.reserve(static_cast<size_t>(rows_ * cols_ * 16));
}

void Renderer::resize(int rows, int cols) {
    rows_ = std::max(1, rows);
    cols_ = std::max(1, cols);
    prev_frame_.assign(static_cast<size_t>(rows_ * cols_), RenderedCell{});
    curr_frame_.assign(static_cast<size_t>(rows_ * cols_), RenderedCell{});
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
            buf += ";38;2;";
            buf += std::to_string(style.fg.r);
            buf.push_back(';');
            buf += std::to_string(style.fg.g);
            buf.push_back(';');
            buf += std::to_string(style.fg.b);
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
            buf += ";48;2;";
            buf += std::to_string(style.bg.r);
            buf.push_back(';');
            buf += std::to_string(style.bg.g);
            buf.push_back(';');
            buf += std::to_string(style.bg.b);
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

void Renderer::render(VTermScreenWrapper& vterm, const SnowEngine& snow) {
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

    // Build composite frame: base terminal cells + snow caps + falling flakes (when not in altscreen)
    for (int r = 0; r < rows_; ++r) {
        for (int c = 0; c < cols_; ++c) {
            size_t i = static_cast<size_t>(r * cols_ + c);
            ScreenCell sc = vterm.getCell(r, c);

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
