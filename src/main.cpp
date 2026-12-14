#include "config.hpp"
#include "pty.hpp"
#include "renderer.hpp"
#include "shoveler.hpp"
#include "snow_engine.hpp"
#include "terminal.hpp"
#include "vterm_screen.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <iostream>
#include <poll.h>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

void printUsage(const char* prog) {
    std::cout
        << "Usage: " << prog << " [options] [-- command [args...]]\n"
        << "\n"
        << "Transparent Linux PTY proxy with falling snow and accumulating snow caps.\n"
        << "\n"
        << "Options:\n"
        << "  -c, --config <path>   Path to JSON configuration file\n"
        << "  -h, --help            Show this help message and exit\n"
        << "  -v, --version         Show version and exit\n";
}

} // namespace

int main(int argc, char* argv[]) {
    std::string config_path;
    std::vector<std::string> command;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            printUsage(argv[0]);
            return 0;
        }
        if (arg == "-v" || arg == "--version") {
            std::cout << "snowterm 1.0.0\n";
            return 0;
        }
        if (arg == "-c" || arg == "--config") {
            if (i + 1 >= argc) {
                std::cerr << "snowterm: missing argument for " << arg << "\n";
                return 1;
            }
            config_path = argv[++i];
            continue;
        }
        if (arg == "--") {
            for (int j = i + 1; j < argc; ++j) {
                command.emplace_back(argv[j]);
            }
            break;
        }
        std::cerr << "snowterm: unknown option '" << arg << "'\n";
        printUsage(argv[0]);
        return 1;
    }

    snowterm::Config config = snowterm::Config::load(config_path);

    snowterm::Terminal terminal;
    if (!terminal.init()) {
        std::cerr << "snowterm: must be run inside an interactive terminal (TTY)\n";
        return 1;
    }

    int rows = 24;
    int cols = 80;
    terminal.getWindowSize(rows, cols);

    snowterm::Pty pty;
    if (!pty.spawn(rows, cols, command)) {
        terminal.restore();
        std::cerr << "snowterm: failed to spawn child shell via forkpty()\n";
        return 1;
    }

    // Clear visible screen so libvterm starts aligned with the outer terminal
    constexpr const char kInitClear[] = "\x1b[2J\x1b[H";
    snowterm::Terminal::writeAll(STDOUT_FILENO, kInitClear, sizeof(kInitClear) - 1);

    snowterm::VTermScreenWrapper vterm(rows, cols, [&pty](const char* data, size_t len) {
        pty.write(data, len);
    });
    snowterm::SnowEngine snow(rows, cols, config);
    snowterm::Shoveler shoveler(rows, cols, config);
    snowterm::Renderer renderer(rows, cols, config);

    std::vector<uint8_t> text_mask;
    renderer.render(vterm, snow, shoveler);

    using Clock = std::chrono::steady_clock;
    const int frame_ms = std::max(1, 1000 / config.fps); // 50 ms at 20 FPS
    const auto frame_interval = std::chrono::milliseconds(frame_ms);

    auto last_physics = Clock::now();
    auto next_tick = last_physics + frame_interval;

    bool running = true;
    int exit_code = 0;

    char io_buf[8192];

    while (running) {
        auto now = Clock::now();
        int timeout_ms = frame_ms;
        if (now >= next_tick) {
            timeout_ms = 0;
        } else {
            auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(next_tick - now).count();
            timeout_ms = static_cast<int>(std::clamp<long long>(rem, 0, frame_ms));
        }

        struct pollfd fds[3]{};
        fds[0].fd = STDIN_FILENO;
        fds[0].events = POLLIN;
        fds[1].fd = pty.masterFd();
        fds[1].events = POLLIN;
        fds[2].fd = terminal.signalFd();
        fds[2].events = POLLIN;

        int ready = ::poll(fds, 3, timeout_ms);
        if (ready < 0) {
            if (errno == EINTR) continue;
            break;
        }

        bool need_render = false;
        bool pty_data_received = false;

        // 1. Process signals (SIGWINCH, SIGCHLD, SIGINT/SIGTERM)
        if (ready > 0 && (fds[2].revents & POLLIN)) {
            snowterm::SignalEvents sig = terminal.consumeSignals();

            if (sig.winch) {
                int new_rows = rows;
                int new_cols = cols;
                terminal.getWindowSize(new_rows, new_cols);
                if (new_rows != rows || new_cols != cols) {
                    rows = new_rows;
                    cols = new_cols;
                    pty.resize(rows, cols);
                    vterm.resize(rows, cols);
                    snow.resize(rows, cols);
                    shoveler.resize(rows, cols);
                    renderer.resize(rows, cols);
                    need_render = true;
                }
            }

            if (sig.chld) {
                if (pty.checkChildExited(exit_code)) {
                    running = false;
                }
            }

            if (sig.terminate) {
                running = false;
            }
        }

        // 2. Forward user keyboard/mouse input transparently from STDIN to child PTY
        if (ready > 0 && (fds[0].revents & POLLIN)) {
            for (;;) {
                ssize_t n = ::read(STDIN_FILENO, io_buf, sizeof(io_buf));
                if (n > 0) {
                    if (!pty.write(io_buf, static_cast<size_t>(n))) {
                        running = false;
                        break;
                    }
                } else {
                    if (n == 0) {
                        running = false;
                    } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                        running = false;
                    }
                    break;
                }
            }
        }

        // 3. Read child shell output from PTY and feed libvterm
        if (ready > 0 && (fds[1].revents & (POLLIN | POLLHUP | POLLERR))) {
            size_t total_read = 0;
            constexpr size_t kMaxChunkPerIter = 65536;

            while (total_read < kMaxChunkPerIter) {
                ssize_t n = pty.read(io_buf, sizeof(io_buf));
                if (n > 0) {
                    vterm.feed(io_buf, static_cast<size_t>(n));
                    total_read += static_cast<size_t>(n);
                    pty_data_received = true;
                } else if (n == 0) {
                    running = false;
                    break;
                } else {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        break;
                    }
                    if (errno == EINTR) {
                        continue;
                    }
                    // EIO indicates the slave side of the PTY was closed
                    running = false;
                    break;
                }
            }

            if ((fds[1].revents & POLLHUP) && total_read == 0) {
                running = false;
            }
        }

        if (!running) {
            pty.checkChildExited(exit_code);
            break;
        }

        // 4. Advance snow physics at configured FPS (20 FPS / 50 ms) and render
        now = Clock::now();
        if (now >= next_tick) {
            float dt = std::chrono::duration<float>(now - last_physics).count();
            last_physics = now;
            next_tick = now + frame_interval;

            if (!vterm.isAltScreen()) {
                vterm.buildTextMask(text_mask);
                auto scrolls = vterm.consumeScrollEvents();
                snow.update(dt, text_mask, scrolls);
                shoveler.update(dt, snow, text_mask);
                snow.resetFallingSnow();
                vterm.consumeDirty();
                need_render = true;
            } else {
                // Alternate screen active (vim/htop): hide snow and only redraw when dirty
                (void)vterm.consumeScrollEvents();
                snow.resetFallingSnow();
                if (vterm.consumeDirty()) {
                    need_render = true;
                }
            }
        } else if (pty_data_received) {
            // Immediate pass on PTY output for low-latency typing feedback
            if (!vterm.isAltScreen()) {
                vterm.buildTextMask(text_mask);
                auto scrolls = vterm.consumeScrollEvents();
                snow.update(0.0f, text_mask, scrolls);
            } else {
                (void)vterm.consumeScrollEvents();
            }
            if (vterm.consumeDirty()) {
                need_render = true;
            }
        }

        if (need_render) {
            renderer.render(vterm, snow, shoveler);
        }
    }

    terminal.restore();
    return exit_code;
}
