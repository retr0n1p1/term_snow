#include "pty.hpp"
#include "terminal.hpp"

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <pwd.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif

namespace snowterm {

namespace {

std::string resolveShell() {
    if (const char* env_shell = std::getenv("SHELL"); env_shell && *env_shell) {
        return env_shell;
    }
    if (struct passwd* pw = ::getpwuid(::getuid()); pw && pw->pw_shell && *pw->pw_shell) {
        return pw->pw_shell;
    }
    return "/bin/sh";
}

} // namespace

Pty::Pty() = default;

Pty::~Pty() {
    closeMaster();
    if (child_pid_ > 0 && !child_reaped_) {
        ::kill(child_pid_, SIGHUP);
        int status = 0;
        ::waitpid(child_pid_, &status, WNOHANG);
    }
}

bool Pty::spawn(int rows, int cols, const std::vector<std::string>& command) {
    struct winsize ws{};
    ws.ws_row = static_cast<unsigned short>(rows);
    ws.ws_col = static_cast<unsigned short>(cols);
    ws.ws_xpixel = 0;
    ws.ws_ypixel = 0;

    pid_t pid = ::forkpty(&master_fd_, nullptr, nullptr, &ws);
    if (pid < 0) {
        master_fd_ = -1;
        return false;
    }

    if (pid == 0) {
        // Child process: restore default signal handlers
        ::signal(SIGWINCH, SIG_DFL);
        ::signal(SIGCHLD, SIG_DFL);
        ::signal(SIGINT, SIG_DFL);
        ::signal(SIGTERM, SIG_DFL);
        ::signal(SIGHUP, SIG_DFL);
        ::signal(SIGPIPE, SIG_DFL);

        ::setenv("TERM", "xterm-256color", 1);
        const char* term_prog = std::getenv("TERM_PROGRAM");
        bool is_apple_terminal = (term_prog && std::string(term_prog) == "Apple_Terminal");
        if (!is_apple_terminal && !std::getenv("COLORTERM")) {
            ::setenv("COLORTERM", "truecolor", 0);
        }

        if (!command.empty()) {
            std::vector<char*> argv;
            argv.reserve(command.size() + 1);
            for (const auto& arg : command) {
                argv.push_back(const_cast<char*>(arg.c_str()));
            }
            argv.push_back(nullptr);
            ::execvp(argv[0], argv.data());
        } else {
            std::string shell = resolveShell();
            char* argv[] = {
                const_cast<char*>(shell.c_str()),
                nullptr
            };
            ::execvp(shell.c_str(), argv);
        }

        ::_exit(127);
    }

    // Parent process
    child_pid_ = pid;
    child_reaped_ = false;

    int flags = ::fcntl(master_fd_, F_GETFL, 0);
    if (flags >= 0) {
        ::fcntl(master_fd_, F_SETFL, flags | O_NONBLOCK);
    }
    int fd_flags = ::fcntl(master_fd_, F_GETFD, 0);
    if (fd_flags >= 0) {
        ::fcntl(master_fd_, F_SETFD, fd_flags | FD_CLOEXEC);
    }

    return true;
}

bool Pty::resize(int rows, int cols) {
    if (master_fd_ < 0) return false;
    struct winsize ws{};
    ws.ws_row = static_cast<unsigned short>(rows);
    ws.ws_col = static_cast<unsigned short>(cols);
    return ::ioctl(master_fd_, TIOCSWINSZ, &ws) == 0;
}

ssize_t Pty::read(char* buf, size_t max_len) {
    if (master_fd_ < 0) return 0;
    return ::read(master_fd_, buf, max_len);
}

bool Pty::write(const char* data, size_t len) {
    if (master_fd_ < 0) return false;
    return Terminal::writeAll(master_fd_, data, len);
}

bool Pty::checkChildExited(int& exit_code) {
    if (child_pid_ <= 0 || child_reaped_) {
        return true;
    }

    int status = 0;
    pid_t res = ::waitpid(child_pid_, &status, WNOHANG);
    if (res == child_pid_) {
        child_reaped_ = true;
        if (WIFEXITED(status)) {
            exit_code = WEXITSTATUS(status);
        } else if (WIFSIGNALED(status)) {
            exit_code = 128 + WTERMSIG(status);
        } else {
            exit_code = 0;
        }
        return true;
    }
    if (res < 0 && errno == ECHILD) {
        child_reaped_ = true;
        exit_code = 0;
        return true;
    }
    return false;
}

void Pty::closeMaster() {
    if (master_fd_ >= 0) {
        ::close(master_fd_);
        master_fd_ = -1;
    }
}

} // namespace snowterm
