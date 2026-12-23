/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "agent.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/* Milliseconds. A browser may stand still meanwhile, so the app has to react at
 * once. Only the user may take long, and for that the app has a shorter limit
 * of its own. */
enum { REACTION_TIME = 2000, SIGNING_TIME = 15 * 60 * 1000 };

void agent_find(struct sockaddr_un *address)
{
    const char *path = secure_getenv(VTK_SOCKET_ENV);
    const char *directory = secure_getenv("XDG_RUNTIME_DIR");
    const size_t size = sizeof address->sun_path;
    int length;
    if (path && *path)
        length = snprintf(address->sun_path, size, "%s", path);
    else if (directory && *directory)
        length = snprintf(address->sun_path, size, "%s/" VTK_SOCKET_DIR "/" VTK_SOCKET_NAME, directory);
    else
        length = snprintf(address->sun_path, size, "/run/user/%u/" VTK_SOCKET_DIR "/" VTK_SOCKET_NAME, getuid());
    /* The app cannot listen at a path that does not fit either. connect()
     * refuses AF_UNSPEC here, so the app counts as not running. */
    address->sun_family = length >= 0 && (size_t)length < size ? AF_UNIX : AF_UNSPEC;
}

int64_t agent_clock(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (int64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

static enum agent_result connect_to_app(int socket, const struct sockaddr_un *address, int64_t deadline)
{
    struct ucred app;
    socklen_t size = sizeof app;
    for (;;) {
        const int64_t left = deadline - agent_clock();
        if (left <= 0)
            return AGENT_STUCK;
        /* connect() waits only when the app has stopped accepting connections. */
        const struct timeval limit = { .tv_sec = left / 1000, .tv_usec = left % 1000 * 1000 };
        if (setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof limit) == 0
            && connect(socket, (const struct sockaddr *)address, sizeof *address) == 0)
            break;
        if (errno == EAGAIN)
            return AGENT_STUCK;
        if (errno != EINTR)
            return AGENT_GONE;
    }
    if (getsockopt(socket, SOL_SOCKET, SO_PEERCRED, &app, &size) != 0 || app.uid != getuid())
        return AGENT_GONE;
    return AGENT_OK;
}

/* AGENT_OK also when the connection has ended: the next transfer finds out. */
static enum agent_result wait_for(int socket, short events, int64_t deadline)
{
    struct pollfd ready = { .fd = socket, .events = events };
    for (;;) {
        const int64_t left = deadline - agent_clock();
        if (left <= 0)
            return AGENT_STUCK;
        const int count = poll(&ready, 1, (int)left);
        if (count > 0)
            return AGENT_OK;
        if (count < 0 && errno != EINTR)
            return AGENT_NO_RESOURCES;
    }
}

static enum agent_result send_all(int socket, const unsigned char *data, size_t size, int64_t deadline)
{
    while (size > 0) {
        const ssize_t sent = send(socket, data, size, MSG_DONTWAIT | MSG_NOSIGNAL);
        if (sent >= 0) {
            data += sent;
            size -= (size_t)sent;
        } else if (errno == EAGAIN) {
            const enum agent_result result = wait_for(socket, POLLOUT, deadline);
            if (result != AGENT_OK)
                return result;
        } else if (errno != EINTR) {
            return AGENT_GONE;
        }
    }
    return AGENT_OK;
}

static enum agent_result receive_all(int socket, unsigned char *data, size_t size, int64_t deadline)
{
    while (size > 0) {
        const ssize_t received = recv(socket, data, size, MSG_DONTWAIT);
        if (received > 0) {
            data += received;
            size -= (size_t)received;
        } else if (received == 0) {
            return AGENT_GONE;
        } else if (errno == EAGAIN) {
            const enum agent_result result = wait_for(socket, POLLIN, deadline);
            if (result != AGENT_OK)
                return result;
        } else if (errno != EINTR) {
            return AGENT_GONE;
        }
    }
    return AGENT_OK;
}

static enum agent_result receive_answer(int socket, uint16_t type, struct answer *answer, int64_t deadline)
{
    unsigned char header[VTK_HEADER_SIZE];
    uint32_t size;
    enum agent_result result = receive_all(socket, header, sizeof header, deadline);
    if (result != AGENT_OK)
        return result;
    if (!answer_header(header, type, &answer->status, &size))
        return AGENT_NONSENSE;
    if (size == 0)
        return AGENT_OK;
    answer->payload = malloc(size);
    if (!answer->payload)
        return AGENT_NO_RESOURCES;
    answer->size = size;
    result = receive_all(socket, answer->payload, size, deadline);
    if (result != AGENT_OK) {
        free(answer->payload);
        answer->payload = NULL;
    }
    return result;
}

void agent_ask(int socket, const struct sockaddr_un *address, const struct request *request, struct answer *answer)
{
    const int64_t start = agent_clock();
    *answer = (struct answer){ .payload = NULL };
    answer->result = connect_to_app(socket, address, start + REACTION_TIME);
    if (answer->result == AGENT_OK)
        answer->result = send_all(socket, request->bytes, request->size, start + REACTION_TIME);
    if (answer->result == AGENT_OK)
        answer->result = receive_answer(socket, request->type, answer,
                                        start + (request->type == VTK_SIGN ? SIGNING_TIME : REACTION_TIME));
}
