#pragma once

#include "config.hpp"
#include "shoveler.hpp"
#include "snow_engine.hpp"
#include "vterm_screen.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace snowterm {

struct RenderedCell {
    std::string utf8 = " ";
    uint8_t width = 1;
    bool is_continuation = false;
    CellStyle style;

    bool operator==(const RenderedCell& other) const {
        return utf8 == other.utf8 &&
               width == other.width &&
               is_continuation == other.is_continuation &&
               style == other.style;
    }
    bool operator!=(const RenderedCell& other) const {
        return !(*this == other);
    }
};

class Renderer {
public:
    Renderer(int rows, int cols, const Config& config);

    void resize(int rows, int cols);
    void invalidate() { force_full_ = true; }

    void render(VTermScreenWrapper& vterm, const SnowEngine& snow, const Shoveler& shoveler);

private:
    void appendSgr(std::string& buf, const CellStyle& style) const;
    void appendCursorPos(std::string& buf, int row, int col) const;
    void appendMouseMode(std::string& buf, int mode) const;

    int rows_ = 0;
    int cols_ = 0;
    Config config_;

    std::vector<RenderedCell> prev_frame_;
    std::vector<RenderedCell> curr_frame_;
    std::vector<uint8_t> text_cells_;
    std::string out_buf_;

    bool force_full_ = true;
    int last_cursor_shape_ = -1;
    bool use_truecolor_ = true;
};

} // namespace snowterm
