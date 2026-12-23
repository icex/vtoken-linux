/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "testing.h"

#include <errno.h>
#include <fcntl.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

const char *pki;

static pid_t app_process;
static FILE *commands, *answers;
static int queue[200], queued;

void check_failed(const char *file, int line, const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    fprintf(stderr, "%s:%d: check failed: ", file, line);
    vfprintf(stderr, format, arguments);
    fputc('\n', stderr);
    va_end(arguments);
    _exit(1);
}

double now(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (double)time.tv_sec + (double)time.tv_nsec / 1e9;
}

void sleep_until(double time)
{
    for (double left; (left = time - now()) > 0;)
        usleep((useconds_t)(left < 0.5 ? left * 1e6 : 5e5));
}

/* The fake app */

void app_start(void)
{
    int to_app[2], from_app[2];
    CHECK(pipe2(to_app, O_CLOEXEC) == 0 && pipe2(from_app, O_CLOEXEC) == 0);
    app_process = fork();
    CHECK(app_process >= 0);
    if (app_process == 0) {
        /* However this program ends, the app must not stay behind frozen. Once
         * awake it sees the end of its input and cleans up. */
        prctl(PR_SET_PDEATHSIG, SIGCONT);
        dup2(to_app[0], STDIN_FILENO);
        dup2(from_app[1], STDOUT_FILENO);
        execl(TEST_PYTHON, TEST_PYTHON, "-B", TEST_FAKE_APP, pki, (char *)NULL);
        _exit(127);
    }
    close(to_app[0]);
    close(from_app[1]);
    commands = fdopen(to_app[1], "w");
    answers = fdopen(from_app[0], "r");
    char path[256];
    CHECK(commands && answers && fgets(path, sizeof path, answers));
    path[strcspn(path, "\n")] = '\0';
    setenv("VTOKEN_SOCKET", path, 1);
}

const char *app(const char *format, ...)
{
    static char answer[4096];
    va_list arguments;
    va_start(arguments, format);
    vfprintf(commands, format, arguments);
    va_end(arguments);
    fputc('\n', commands);
    fflush(commands);
    CHECK(fgets(answer, sizeof answer, answers));
    answer[strcspn(answer, "\n")] = '\0';
    return answer;
}

long app_number(const char *command)
{
    char *end;
    const char *answer = app("%s", command);
    const long number = strtol(answer, &end, 10);
    CHECK(end != answer && *end == '\0');
    return number;
}

void app_wait_for(const char *command, long number)
{
    const double limit = now() + 5;
    while (app_number(command) != number) {
        if (now() > limit)
            check_failed(__FILE__, __LINE__, "\"%s\" is still not %ld", command, number);
        usleep(2000);
    }
}

void app_freeze(void)
{
    CHECK(kill(app_process, SIGSTOP) == 0);
}

void app_fill_queue(void)
{
    struct sockaddr_un address = { .sun_family = AF_UNIX };
    snprintf(address.sun_path, sizeof address.sun_path, "%s", getenv("VTOKEN_SOCKET"));
    do {
        CHECK(queued < (int)(sizeof queue / sizeof *queue));
        queue[queued] = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    } while (connect(queue[queued++], (struct sockaddr *)&address, sizeof address) == 0);
    CHECK(errno == EAGAIN);
}

void app_thaw(void)
{
    CHECK(kill(app_process, SIGCONT) == 0);
    while (queued > 0)
        close(queue[--queued]);
}

/* Certificates and signatures */

static FILE *open_pki_file(const char *name)
{
    char path[4096];
    CHECK(snprintf(path, sizeof path, "%s/%s", pki, name) < (int)sizeof path);
    FILE *file = fopen(path, "rb");
    if (!file)
        check_failed(__FILE__, __LINE__, "cannot open %s", path);
    return file;
}

unsigned char *read_pki_file(const char *name, size_t *size)
{
    FILE *file = open_pki_file(name);
    unsigned char *content = malloc(65536);
    CHECK(content);
    *size = fread(content, 1, 65536, file);
    CHECK(*size > 0 && *size < 65536);
    fclose(file);
    return content;
}

void sha256_info(const unsigned char hash[SHA256_SIZE], unsigned char info[SHA256_INFO_SIZE])
{
    static const unsigned char prefix[] = { 0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01,
                                            0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20 };
    memcpy(info, prefix, sizeof prefix);
    memcpy(info + sizeof prefix, hash, SHA256_SIZE);
}

bool signature_is_valid(const char *certificate, const char *digest, int salt, const unsigned char *hash,
                        size_t hash_size, const unsigned char *signature, size_t signature_size)
{
    char name[64];
    snprintf(name, sizeof name, "%s.pem", certificate);
    FILE *file = open_pki_file(name);
    X509 *x509 = PEM_read_X509(file, NULL, NULL, NULL);
    fclose(file);
    CHECK(x509);
    const EVP_MD *md = EVP_get_digestbyname(digest);
    EVP_PKEY_CTX *context = EVP_PKEY_CTX_new(X509_get0_pubkey(x509), NULL);
    CHECK(md && context && EVP_PKEY_verify_init(context) == 1);
    CHECK(EVP_PKEY_CTX_set_rsa_padding(context, salt < 0 ? RSA_PKCS1_PADDING : RSA_PKCS1_PSS_PADDING) == 1);
    CHECK(EVP_PKEY_CTX_set_signature_md(context, md) == 1);
    CHECK(salt < 0 || EVP_PKEY_CTX_set_rsa_pss_saltlen(context, salt) == 1);
    const bool valid = EVP_PKEY_verify(context, signature, signature_size, hash, hash_size) == 1;
    EVP_PKEY_CTX_free(context);
    X509_free(x509);
    return valid;
}
