#include "vterm_screen.hpp"

#include <algorithm>
#include <utility>

namespace snowterm {

VTermScreenWrapper::VTermScreenWrapper(int rows, int cols, OutputCallback output_cb)
    : output_cb_(std::move(output_cb)), rows_(rows), cols_(cols) {
    vt_ = vterm_new(rows, cols);
    vterm_set_utf8(vt_, 1);
    vterm_output_set_callback(vt_, &VTermScreenWrapper::onOutput, this);

    screen_ = vterm_obtain_screen(vt_);
    vterm_screen_enable_altscreen(screen_, 1);

    callbacks_.damage = &VTermScreenWrapper::onDamage;
    callbacks_.moverect = &VTermScreenWrapper::onMoveRect;
    callbacks_.movecursor = &VTermScreenWrapper::onMoveCursor;
    callbacks_.settermprop = &VTermScreenWrapper::onSetTermProp;
    callbacks_.bell = &VTermScreenWrapper::onBell;
    callbacks_.resize = &VTermScreenWrapper::onResize;
    callbacks_.sb_pushline = &VTermScreenWrapper::onSbPushLine;
    callbacks_.sb_popline = &VTermScreenWrapper::onSbPopLine;

    vterm_screen_set_callbacks(screen_, &callbacks_, this);
    vterm_screen_set_damage_merge(screen_, VTERM_DAMAGE_SCROLL);
    vterm_screen_reset(screen_, 1);
}

VTermScreenWrapper::~VTermScreenWrapper() {
    if (vt_) {
        vterm_free(vt_);
        vt_ = nullptr;
        screen_ = nullptr;
    }
}

void VTermScreenWrapper::feed(const char* data, size_t len) {
    if (!vt_ || len == 0) return;
    vterm_input_write(vt_, data, len);
    vterm_screen_flush_damage(screen_);
}

void VTermScreenWrapper::resize(int rows, int cols) {
    if (!vt_ || rows <= 0 || cols <= 0) return;
    rows_ = rows;
    cols_ = cols;
    vterm_set_size(vt_, rows, cols);
    vterm_screen_flush_damage(screen_);
    dirty_ = true;
}

std::string VTermScreenWrapper::encodeUtf8(uint32_t cp) {
    std::string out;
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    return out;
}

bool VTermScreenWrapper::isSolidCodepoint(uint32_t cp) {
    if (cp == 0) return false;
    if (cp == 0x20 || cp == 0x09 || cp == 0x0A || cp == 0x0D || cp == 0x0B || cp == 0x0C) {
        return false;
    }
    // Non-breaking space and common Unicode whitespace
    if (cp == 0x00A0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) ||
        cp == 0x202F || cp == 0x205F || cp == 0x3000) {
        return false;
    }
    return true;
}

TermColor VTermScreenWrapper::convertColor(const VTermColor& col, bool is_fg) {
    TermColor tc;
    if (is_fg && VTERM_COLOR_IS_DEFAULT_FG(&col)) {
        tc.kind = TermColor::Kind::Default;
        return tc;
    }
    if (!is_fg && VTERM_COLOR_IS_DEFAULT_BG(&col)) {
        tc.kind = TermColor::Kind::Default;
        return tc;
    }
    if (VTERM_COLOR_IS_RGB(&col)) {
        tc.kind = TermColor::Kind::Rgb;
        tc.r = col.rgb.red;
        tc.g = col.rgb.green;
        tc.b = col.rgb.blue;
        return tc;
    }
    if (VTERM_COLOR_IS_INDEXED(&col)) {
        tc.kind = TermColor::Kind::Indexed;
        tc.idx = col.indexed.idx;
        return tc;
    }
    tc.kind = TermColor::Kind::Default;
    return tc;
}

ScreenCell VTermScreenWrapper::getCell(int row, int col) const {
    ScreenCell out;
    out.utf8 = " ";
    out.width = 1;
    out.is_text = false;
    out.is_continuation = false;

    if (!screen_ || row < 0 || row >= rows_ || col < 0 || col >= cols_) {
        return out;
    }

    VTermScreenCell vcell{};
    VTermPos pos{row, col};
    vterm_screen_get_cell(screen_, pos, &vcell);

    out.width = vcell.width > 0 ? static_cast<uint8_t>(vcell.width) : 1;
    out.style.fg = convertColor(vcell.fg, true);
    out.style.bg = convertColor(vcell.bg, false);
    out.style.bold = static_cast<uint8_t>(vcell.attrs.bold);
    out.style.underline = static_cast<uint8_t>(vcell.attrs.underline);
    out.style.italic = static_cast<uint8_t>(vcell.attrs.italic);
    out.style.blink = static_cast<uint8_t>(vcell.attrs.blink);
    out.style.reverse = static_cast<uint8_t>(vcell.attrs.reverse);
    out.style.conceal = static_cast<uint8_t>(vcell.attrs.conceal);
    out.style.strike = static_cast<uint8_t>(vcell.attrs.strike);

    if (vcell.chars[0] == static_cast<uint32_t>(-1)) {
        // Explicit continuation marker in some libvterm versions
        out.is_continuation = true;
        out.utf8.clear();
        return out;
    }

    if (vcell.chars[0] != 0) {
        out.utf8.clear();
        for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && vcell.chars[i] != 0; ++i) {
            out.utf8 += encodeUtf8(vcell.chars[i]);
        }
        out.is_text = isSolidCodepoint(vcell.chars[0]);
    } else {
        out.utf8 = " ";
        out.is_text = false;
    }

    return out;
}

void VTermScreenWrapper::buildTextMask(std::vector<uint8_t>& mask) const {
    mask.assign(static_cast<size_t>(rows_ * cols_), 0);
    if (!screen_) return;

    VTermScreenCell vcell{};
    for (int r = 0; r < rows_; ++r) {
        for (int c = 0; c < cols_; ++c) {
            VTermPos pos{r, c};
            vterm_screen_get_cell(screen_, pos, &vcell);

            bool solid = (vcell.chars[0] != 0 &&
                          vcell.chars[0] != static_cast<uint32_t>(-1) &&
                          isSolidCodepoint(vcell.chars[0]));
            if (solid) {
                mask[static_cast<size_t>(r * cols_ + c)] = 1;
                if (vcell.width == 2 && c + 1 < cols_) {
                    mask[static_cast<size_t>(r * cols_ + c + 1)] = 1;
                    ++c;
                }
            }
        }
    }
}

bool VTermScreenWrapper::consumeAltScreenChanged(bool& now_alt) {
    if (!alt_screen_changed_) return false;
    alt_screen_changed_ = false;
    now_alt = alt_screen_;
    return true;
}

bool VTermScreenWrapper::consumeDirty() {
    bool d = dirty_;
    dirty_ = false;
    return d;
}

bool VTermScreenWrapper::consumeBell() {
    bool b = bell_pending_;
    bell_pending_ = false;
    return b;
}

bool VTermScreenWrapper::consumeTitleChanged(std::string& out_title) {
    if (!title_changed_) return false;
    title_changed_ = false;
    out_title = title_;
    return true;
}

bool VTermScreenWrapper::consumeMouseModeChanged(int& out_mode) {
    if (!mouse_changed_) return false;
    mouse_changed_ = false;
    out_mode = mouse_mode_;
    return true;
}

std::vector<ScrollEvent> VTermScreenWrapper::consumeScrollEvents() {
    std::vector<ScrollEvent> events;
    events.swap(scroll_events_);
    return events;
}

void VTermScreenWrapper::onOutput(const char* s, size_t len, void* user) {
    auto* self = static_cast<VTermScreenWrapper*>(user);
    if (self && self->output_cb_ && len > 0) {
        self->output_cb_(s, len);
    }
}

int VTermScreenWrapper::onDamage(VTermRect /*rect*/, void* user) {
    auto* self = static_cast<VTermScreenWrapper*>(user);
    if (self) {
        self->dirty_ = true;
    }
    return 1;
}

int VTermScreenWrapper::onMoveRect(VTermRect dest, VTermRect src, void* user) {
    auto* self = static_cast<VTermScreenWrapper*>(user);
    if (self) {
        self->dirty_ = true;
        if (!self->alt_screen_ && src.start_row > dest.start_row && src.start_col == dest.start_col) {
            ScrollEvent ev;
            ev.top = dest.start_row;
            ev.bottom = src.end_row;
            ev.left = dest.start_col;
            ev.right = dest.end_col;
            ev.delta_up = src.start_row - dest.start_row;
            self->scroll_events_.push_back(ev);
        }
    }
    return 0;
}

int VTermScreenWrapper::onMoveCursor(VTermPos pos, VTermPos /*oldpos*/, int visible, void* user) {
    auto* self = static_cast<VTermScreenWrapper*>(user);
    if (self) {
        self->cursor_.row = pos.row;
        self->cursor_.col = pos.col;
        self->cursor_.visible = (visible != 0);
        self->dirty_ = true;
    }
    return 1;
}

int VTermScreenWrapper::onSetTermProp(VTermProp prop, VTermValue* val, void* user) {
    auto* self = static_cast<VTermScreenWrapper*>(user);
    if (!self || !val) return 0;

    switch (prop) {
        case VTERM_PROP_ALTSCREEN: {
            bool next = (val->boolean != 0);
            if (next != self->alt_screen_) {
                self->alt_screen_ = next;
                self->alt_screen_changed_ = true;
                self->dirty_ = true;
            }
            return 1;
        }
        case VTERM_PROP_CURSORVISIBLE:
            self->cursor_.visible = (val->boolean != 0);
            self->dirty_ = true;
            return 1;
        case VTERM_PROP_CURSORSHAPE:
            self->cursor_.shape = val->number;
            self->dirty_ = true;
            return 1;
        case VTERM_PROP_TITLE:
            if (val->string.initial) {
                self->title_accum_.clear();
            }
            if (val->string.str && val->string.len > 0) {
                self->title_accum_.append(val->string.str, val->string.len);
            }
            if (val->string.final) {
                self->title_ = self->title_accum_;
                self->title_changed_ = true;
            }
            return 1;
        case VTERM_PROP_MOUSE:
            if (self->mouse_mode_ != val->number) {
                self->mouse_mode_ = val->number;
                self->mouse_changed_ = true;
            }
            return 1;
        default:
            return 0;
    }
}

int VTermScreenWrapper::onBell(void* user) {
    auto* self = static_cast<VTermScreenWrapper*>(user);
    if (self) {
        self->bell_pending_ = true;
    }
    return 1;
}

int VTermScreenWrapper::onResize(int rows, int cols, void* user) {
    auto* self = static_cast<VTermScreenWrapper*>(user);
    if (self) {
        self->rows_ = rows;
        self->cols_ = cols;
        self->dirty_ = true;
    }
    return 1;
}

int VTermScreenWrapper::onSbPushLine(int /*cols*/, const VTermScreenCell* /*cells*/, void* /*user*/) {
    return 0;
}

int VTermScreenWrapper::onSbPopLine(int /*cols*/, VTermScreenCell* /*cells*/, void* /*user*/) {
    return 0;
}

} // namespace snowterm
