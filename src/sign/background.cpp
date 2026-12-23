// SPDX-License-Identifier: GPL-3.0-or-later
#include "background.h"

#include <cerrno>
#include <fcntl.h>
#include <sys/wait.h>
#include <system_error>
#include <unistd.h>

namespace vtoken::sign {

namespace {

[[noreturn]] void waitForChild(pid_t child, int news)
{
    char byte;
    ssize_t received;
    do {
        received = read(news, &byte, 1);
    } while (received < 0 && errno == EINTR);
    if (received == 1)
        _exit(0);

    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
    _exit(WIFEXITED(status) && WEXITSTATUS(status) != 0 ? WEXITSTATUS(status) : 1);
}

} // namespace

Background::Background()
{
    int ends[2];
    if (pipe2(ends, O_CLOEXEC) != 0)
        throw std::system_error(errno, std::generic_category(), "pipe");
    const pid_t child = fork();
    if (child < 0)
        throw std::system_error(errno, std::generic_category(), "fork");
    if (child > 0) {
        close(ends[1]);
        waitForChild(child, ends[0]);
    }
    close(ends[0]);
    m_waiting = ends[1];
    setsid();
}

void Background::ready()
{
    const int nothing = open("/dev/null", O_RDWR | O_CLOEXEC);
    if (nothing < 0)
        throw std::system_error(errno, std::generic_category(), "/dev/null");
    for (const int standard : {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO})
        dup2(nothing, standard);
    if (nothing > STDERR_FILENO)
        close(nothing);

    const char byte = 0;
    [[maybe_unused]] const ssize_t sent = write(m_waiting, &byte, 1);
    close(m_waiting);
}

} // namespace vtoken::sign
