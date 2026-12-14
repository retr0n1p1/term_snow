#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <vterm.h>

namespace snowterm {

struct TermColor {
    enum class Kind : uint8_t {
        Default,
        Indexed,
        Rgb
    };

    Kind kind = Kind::Default;
    uint8_t idx = 0;
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;

    bool operator==(const TermColor& other) const {
        if (kind != other.kind) return false;
        if (kind == Kind::Indexed) return idx == other.idx;
        if (kind == Kind::Rgb) return r == other.r && g == other.g && b == other.b;
        return true;
    }
    bool operator!=(const TermColor& other) const {
        return !(*this == other);
    }
};

struct CellStyle {
    TermColor fg;
    TermColor bg;
    uint8_t bold = 0;
    uint8_t underline = 0;
    uint8_t italic = 0;
    uint8_t blink = 0;
    uint8_t reverse = 0;
    uint8_t conceal = 0;
    uint8_t strike = 0;

    bool operator==(const CellStyle& other) const {
        return fg == other.fg &&
               bg == other.bg &&
               bold == other.bold &&
               underline == other.underline &&
               italic == other.italic &&
               blink == other.blink &&
               reverse == other.reverse &&
               conceal == other.conceal &&
               strike == other.strike;
    }
    bool operator!=(const CellStyle& other) const {
        return !(*this == other);
    }
};

struct ScreenCell {
    std::string utf8;           // UTF-8 encoded character(s) or " " if empty
    uint8_t width = 1;          // display width (1 or 2)
    bool is_text = false;       // true if non-whitespace visible character
    bool is_continuation = false; // trailing half of a width-2 character
    CellStyle style;
};

struct CursorState {
    int row = 0;
    int col = 0;
    bool visible = true;
    int shape = VTERM_PROP_CURSORSHAPE_BLOCK;
};

struct ScrollEvent {
    int top = 0;       // inclusive destination top row
    int bottom = 0;    // exclusive source bottom row
    int left = 0;      // inclusive left col
    int right = 0;     // exclusive right col
    int delta_up = 0;  // positive number of rows scrolled up
};

class VTermScreenWrapper {
public:
    using OutputCallback = std::function<void(const char*, size_t)>;

    VTermScreenWrapper(int rows, int cols, OutputCallback output_cb = {});
    ~VTermScreenWrapper();

    VTermScreenWrapper(const VTermScreenWrapper&) = delete;
    VTermScreenWrapper& operator=(const VTermScreenWrapper&) = delete;

    void feed(const char* data, size_t len);
    void resize(int rows, int cols);

    int rows() const { return rows_; }
    int cols() const { return cols_; }

    ScreenCell getCell(int row, int col) const;
    void buildTextMask(std::vector<uint8_t>& mask) const;

    const CursorState& cursor() const { return cursor_; }
    bool isAltScreen() const { return alt_screen_; }

    bool consumeAltScreenChanged(bool& now_alt);
    bool consumeDirty();
    bool consumeBell();
    bool consumeTitleChanged(std::string& out_title);
    bool consumeMouseModeChanged(int& out_mode);
    std::vector<ScrollEvent> consumeScrollEvents();

    static std::string encodeUtf8(uint32_t cp);

private:
    static void onOutput(const char* s, size_t len, void* user);
    static int onDamage(VTermRect rect, void* user);
    static int onMoveRect(VTermRect dest, VTermRect src, void* user);
    static int onMoveCursor(VTermPos pos, VTermPos oldpos, int visible, void* user);
    static int onSetTermProp(VTermProp prop, VTermValue* val, void* user);
    static int onBell(void* user);
    static int onResize(int rows, int cols, void* user);
    static int onSbPushLine(int cols, const VTermScreenCell* cells, void* user);
    static int onSbPopLine(int cols, VTermScreenCell* cells, void* user);

    static bool isSolidCodepoint(uint32_t cp);
    static TermColor convertColor(const VTermColor& col, bool is_fg);

    VTerm* vt_ = nullptr;
    VTermScreen* screen_ = nullptr;
    VTermScreenCallbacks callbacks_{};
    OutputCallback output_cb_;

    int rows_ = 0;
    int cols_ = 0;

    CursorState cursor_;
    bool alt_screen_ = false;
    bool alt_screen_changed_ = false;
    bool dirty_ = true;
    bool bell_pending_ = false;

    std::string title_accum_;
    std::string title_;
    bool title_changed_ = false;

    int mouse_mode_ = VTERM_PROP_MOUSE_NONE;
    bool mouse_changed_ = false;

    std::vector<ScrollEvent> scroll_events_;
};

} // namespace snowterm
