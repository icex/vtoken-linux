/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * A program that uses the module: sends a request from stdin to the app's socket,
 * prints what comes back, and goes on with the next request. The app tells
 * programs apart by the name of their file, so tests copy this one to "firefox"
 * or "brave". With one more argument it hides where its file is, as programs do that
 * protect themselves. */
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
    static char buffer[1 << 16];
    if (argc < 2) {
        fprintf(stderr, "usage: %s SOCKET [hidden] < REQUESTS > ANSWERS\n", argv[0]);
        return 2;
    }
    if (argc > 2)
        prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
    struct sockaddr_un address = { .sun_family = AF_UNIX };
    strncpy(address.sun_path, argv[1], sizeof address.sun_path - 1);

    /* A pipe hands over in one piece what was written to it in one piece. */
    for (ssize_t size; (size = read(STDIN_FILENO, buffer, sizeof buffer)) > 0;) {
        const int connection = socket(AF_UNIX, SOCK_STREAM, 0);
        if (connect(connection, (const struct sockaddr *)&address, sizeof address) != 0
            || write(connection, buffer, (size_t)size) != size) {
            perror(argv[1]);
            return 1;
        }
        for (ssize_t received; (received = read(connection, buffer, sizeof buffer)) > 0;)
            fwrite(buffer, 1, (size_t)received, stdout);
        fflush(stdout);
        close(connection);
    }
    return 0;
}
