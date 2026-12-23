/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Asking the vtoken app: one connection, one request, one answer.
 */
#ifndef AGENT_H
#define AGENT_H

#include "wire.h"

#include <sys/un.h>

enum agent_result {
    AGENT_OK,
    AGENT_GONE,        /* it does not run, or has quit before answering */
    AGENT_STUCK,       /* it runs but took too long */
    AGENT_NONSENSE,    /* what it sent is not an answer */
    AGENT_NO_RESOURCES /* this process is out of memory or descriptors */
};

struct answer {
    enum agent_result result;
    /* The rest is for AGENT_OK only. */
    uint32_t status;        /* enum vtk_status, or a number it does not know */
    unsigned char *payload; /* malloc'ed; NULL if there is none */
    size_t size;
};

/* Finds out where the app listens. Reads the environment. */
void agent_find(struct sockaddr_un *address);

/* Milliseconds on a clock that never jumps. */
int64_t agent_clock(void);

/* Sends the request through this new, unconnected socket and waits for the
 * answer: 2 seconds, or 15 minutes for VTK_SIGN. shutdown() on the socket ends
 * the wait. */
void agent_ask(int socket, const struct sockaddr_un *address, const struct request *request, struct answer *answer);

#endif
