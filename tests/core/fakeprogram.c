/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * A program that uses the module: sends stdin to the app's socket and prints
 * what comes back. The app tells programs apart by the name of their file, so
 * tests copy this one to "firefox" or "brave". */
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
    static char buffer[1 << 16];
    if (argc != 2) {
        fprintf(stderr, "usage: %s SOCKET < REQUEST > ANSWER\n", argv[0]);
        return 2;
    }
    const size_t size = fread(buffer, 1, sizeof buffer, stdin);

    struct sockaddr_un address = { .sun_family = AF_UNIX };
    strncpy(address.sun_path, argv[1], sizeof address.sun_path - 1);
    const int connection = socket(AF_UNIX, SOCK_STREAM, 0);
    if (connect(connection, (const struct sockaddr *)&address, sizeof address) != 0
        || write(connection, buffer, size) != (ssize_t)size) {
        perror(argv[1]);
        return 1;
    }
    for (ssize_t received; (received = read(connection, buffer, sizeof buffer)) > 0;)
        fwrite(buffer, 1, (size_t)received, stdout);
    return 0;
}
