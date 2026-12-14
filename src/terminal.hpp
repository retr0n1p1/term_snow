#pragma once

#include <cstddef>
#include <termios.h>

namespace snowterm {

struct SignalEvents {
    bool winch = false;
    bool chld = false;
    bool terminate = false;
};

class Terminal {
public:
    Terminal();
    ~Terminal();

    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;

    bool init();
    void restore();

    bool getWindowSize(int& rows, int& cols) const;

    int signalFd() const { return sig_pipe_[0]; }
    SignalEvents consumeSignals();

    static bool writeAll(int fd, const char* data, size_t len);

private:
    static void signalHandler(int signo);

    struct termios orig_termios_{};
    bool raw_enabled_ = false;
    bool signals_installed_ = false;
    int sig_pipe_[2] = {-1, -1};
};

} // namespace snowterm
