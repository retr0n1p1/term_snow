#pragma once

#include <cstddef>
#include <string>
#include <sys/types.h>
#include <vector>

namespace snowterm {

class Pty {
public:
    Pty();
    ~Pty();

    Pty(const Pty&) = delete;
    Pty& operator=(const Pty&) = delete;

    bool spawn(int rows, int cols, const std::vector<std::string>& command = {});
    bool resize(int rows, int cols);

    ssize_t read(char* buf, size_t max_len);
    bool write(const char* data, size_t len);

    bool checkChildExited(int& exit_code);
    void closeMaster();

    int masterFd() const { return master_fd_; }
    pid_t childPid() const { return child_pid_; }
    bool isOpen() const { return master_fd_ >= 0; }

private:
    int master_fd_ = -1;
    pid_t child_pid_ = -1;
    bool child_reaped_ = false;
};

} // namespace snowterm
