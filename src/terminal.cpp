#include "terminal.hpp"

#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace snowterm {

namespace {

int g_sig_write_fd = -1;

} // namespace

Terminal::Terminal() = default;

Terminal::~Terminal() {
    restore();
}

void Terminal::signalHandler(int signo) {
    if (g_sig_write_fd < 0) return;
    int saved_errno = errno;
    unsigned char sig_byte = static_cast<unsigned char>(signo);
    ssize_t ignored = ::write(g_sig_write_fd, &sig_byte, 1);
    (void)ignored;
    errno = saved_errno;
}

bool Terminal::init() {
    if (!::isatty(STDIN_FILENO) || !::isatty(STDOUT_FILENO)) {
        return false;
    }

    if (::tcgetattr(STDIN_FILENO, &orig_termios_) < 0) {
        return false;
    }

    if (::pipe(sig_pipe_) < 0) {
        return false;
    }
    for (int fd : sig_pipe_) {
        int fl = ::fcntl(fd, F_GETFL, 0);
        if (fl >= 0) ::fcntl(fd, F_SETFL, fl | O_NONBLOCK);
        int fdfl = ::fcntl(fd, F_GETFD, 0);
        if (fdfl >= 0) ::fcntl(fd, F_SETFD, fdfl | FD_CLOEXEC);
    }
    g_sig_write_fd = sig_pipe_[1];

    struct sigaction sa{};
    sa.sa_handler = &Terminal::signalHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;

    ::sigaction(SIGWINCH, &sa, nullptr);
    ::sigaction(SIGCHLD, &sa, nullptr);
    ::sigaction(SIGINT, &sa, nullptr);
    ::sigaction(SIGTERM, &sa, nullptr);
    ::sigaction(SIGHUP, &sa, nullptr);
    ::signal(SIGPIPE, SIG_IGN);
    signals_installed_ = true;

    struct termios raw = orig_termios_;
    ::cfmakeraw(&raw);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;

    if (::tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) < 0) {
        restore();
        return false;
    }
    raw_enabled_ = true;

    // Set STDIN non-blocking for safe poll() loop reads
    int flags = ::fcntl(STDIN_FILENO, F_GETFL, 0);
    if (flags >= 0) {
        ::fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);
    }

    return true;
}

void Terminal::restore() {
    if (raw_enabled_) {
        // Restore terminal visual state cleanly
        constexpr const char kCleanupSeq[] =
            "\x1b[?2026l"     // disable synchronized output
            "\x1b[?1000l"     // disable mouse click tracking
            "\x1b[?1002l"     // disable mouse drag tracking
            "\x1b[?1003l"     // disable mouse any-event tracking
            "\x1b[?1006l"     // disable SGR mouse encoding
            "\x1b[?1049l"     // leave alt screen if active
            "\x1b[0 q"        // reset cursor shape
            "\x1b[?25h"       // show cursor
            "\x1b[0m";        // reset SGR attributes
        writeAll(STDOUT_FILENO, kCleanupSeq, sizeof(kCleanupSeq) - 1);

        int flags = ::fcntl(STDIN_FILENO, F_GETFL, 0);
        if (flags >= 0) {
            ::fcntl(STDIN_FILENO, F_SETFL, flags & ~O_NONBLOCK);
        }

        ::tcsetattr(STDIN_FILENO, TCSAFLUSH, &orig_termios_);
        raw_enabled_ = false;
    }

    if (signals_installed_) {
        ::signal(SIGWINCH, SIG_DFL);
        ::signal(SIGCHLD, SIG_DFL);
        ::signal(SIGINT, SIG_DFL);
        ::signal(SIGTERM, SIG_DFL);
        ::signal(SIGHUP, SIG_DFL);
        signals_installed_ = false;
    }

    g_sig_write_fd = -1;
    if (sig_pipe_[0] >= 0) {
        ::close(sig_pipe_[0]);
        sig_pipe_[0] = -1;
    }
    if (sig_pipe_[1] >= 0) {
        ::close(sig_pipe_[1]);
        sig_pipe_[1] = -1;
    }
}

bool Terminal::getWindowSize(int& rows, int& cols) const {
    struct winsize ws{};
    if (::ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 0 && ws.ws_col > 0) {
        rows = ws.ws_row;
        cols = ws.ws_col;
        return true;
    }
    rows = 24;
    cols = 80;
    return false;
}

SignalEvents Terminal::consumeSignals() {
    SignalEvents ev;
    if (sig_pipe_[0] < 0) return ev;

    unsigned char buf[64];
    for (;;) {
        ssize_t n = ::read(sig_pipe_[0], buf, sizeof(buf));
        if (n <= 0) break;
        for (ssize_t i = 0; i < n; ++i) {
            int signo = static_cast<int>(buf[i]);
            if (signo == SIGWINCH) {
                ev.winch = true;
            } else if (signo == SIGCHLD) {
                ev.chld = true;
            } else if (signo == SIGINT || signo == SIGTERM || signo == SIGHUP) {
                ev.terminate = true;
            }
        }
    }
    return ev;
}

bool Terminal::writeAll(int fd, const char* data, size_t len) {
    size_t offset = 0;
    while (offset < len) {
        ssize_t n = ::write(fd, data + offset, len - offset);
        if (n > 0) {
            offset += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            struct pollfd pfd{};
            pfd.fd = fd;
            pfd.events = POLLOUT;
            ::poll(&pfd, 1, 50);
            continue;
        }
        return false;
    }
    return true;
}

} // namespace snowterm
