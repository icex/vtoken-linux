/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * A stand-in for webserviced.anaf.ro, for tests. The real server is an F5
 * BIG-IP; what was measured there is reproduced here:
 *
 *   - TLS 1.2 without ALPN. The first handshake asks for no certificate.
 *   - A page that needs a login answers "HTTP/1.0 302" to /my.policy.
 *   - GET /my.policy makes the server start a second handshake on the same
 *     connection, which asks for a certificate: names of acceptable issuers,
 *     and no signature algorithm with PSS.
 *   - 180 seconds after asking, it closes the connection.
 *   - A good certificate gets a session cookie and leads back to the page.
 *     None, or one from somebody else, leads to /vdesk/hangup.php3.
 *
 * With --tls13 it asks in the first handshake, like other sites, and answers
 * the page at once. TLS 1.3 has no second handshake, and with an RSA key it
 * allows PSS signatures only.
 *
 * The log has one JSON object per line, with "time", "connection" (counted from
 * 1) and "event":
 *
 *   certificate-requested
 *   handshake              kind (first, second, resumed), version, cipher,
 *                          signature (null if the client did not have to sign),
 *                          subject, verification (null without a certificate)
 *   handshake-failed       reason
 *   gave-up                the time limit has passed
 *   request                path
 *   answer                 status, and location for a redirect
 */
#define _GNU_SOURCE

#include <arpa/inet.h>
#include <getopt.h>
#include <netinet/in.h>
#include <openssl/err.h>
#include <openssl/objects.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define PROTECTED_PAGE "/SPVWS2/rest/listaMesaje"
#define LOGIN_PAGE "/my.policy"
#define REFUSED_PAGE "/vdesk/hangup.php3"
#define SESSION_COOKIE "MRHSession"
#define SESSION_ID_SIZE 32 /* hex digits */

/* For everything except the wait for a certificate. */
#define PATIENCE_SECONDS 60

struct session {
    char id[SESSION_ID_SIZE + 1];
    char *subject;
    struct session *next;
};

struct connection {
    int number;
    SSL *ssl;
    double deadline; /* for what the client has to do next, on the monotonic clock */
};

static struct {
    const char *certificate, *key, *client_ca, *log, *ready_file;
    int port;
    double time_limit;
    bool tls13;
} options = {.time_limit = 180};

static SSL_CTX *tls;
static FILE *log_file;
static struct session *sessions;
static pthread_mutex_t sessions_lock = PTHREAD_MUTEX_INITIALIZER;

static double seconds(clockid_t clock)
{
    struct timespec t;
    clock_gettime(clock, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void set_time_limit(struct connection *c, double limit)
{
    c->deadline = seconds(CLOCK_MONOTONIC) + limit;
}

static double time_left(const struct connection *c)
{
    return c->deadline - seconds(CLOCK_MONOTONIC);
}

/* --- log ------------------------------------------------------------------ */

static void print_json_string(FILE *out, const char *text)
{
    if (!text) {
        fputs("null", out);
        return;
    }
    fputc('"', out);
    for (const unsigned char *c = (const unsigned char *)text; *c; c++) {
        if (*c == '"' || *c == '\\')
            fprintf(out, "\\%c", *c);
        else if (*c < 0x20)
            fprintf(out, "\\u%04x", *c);
        else
            fputc(*c, out);
    }
    fputc('"', out);
}

/* Fields are name and value in turn, ending with NULL. A NULL value is null. */
static void log_event(const struct connection *c, const char *event, ...)
{
    va_list fields;
    va_start(fields, event);
    flockfile(log_file);
    fprintf(log_file, "{\"time\":%.3f,\"connection\":%d,\"event\":", seconds(CLOCK_REALTIME), c->number);
    print_json_string(log_file, event);
    for (const char *name; (name = va_arg(fields, const char *));) {
        fputc(',', log_file);
        print_json_string(log_file, name);
        fputc(':', log_file);
        print_json_string(log_file, va_arg(fields, const char *));
    }
    fputs("}\n", log_file);
    fflush(log_file);
    funlockfile(log_file);
    va_end(fields);
}

/* --- certificates and sessions --------------------------------------------- */

/* "CN=…,O=…,C=…" in UTF-8, or NULL without a certificate. To be freed. */
static char *subject_of(const X509 *certificate)
{
    if (!certificate)
        return NULL;
    BIO *text = BIO_new(BIO_s_mem());
    if (!text)
        return NULL;
    X509_NAME_print_ex(text, X509_get_subject_name(certificate), 0, XN_FLAG_RFC2253 & ~ASN1_STRFLGS_ESC_MSB);
    char *data;
    const long size = BIO_get_mem_data(text, &data);
    char *subject = strndup(data, (size_t)size);
    BIO_free(text);
    return subject;
}

/* The same for the client of this connection, but NULL also if its certificate
 * is not acceptable. */
static char *subject_of_client(const struct connection *c)
{
    return SSL_get_verify_result(c->ssl) == X509_V_OK ? subject_of(SSL_get0_peer_certificate(c->ssl)) : NULL;
}

/* Lets the handshake finish with any certificate: the server judges it
 * afterwards and answers with a page, not with an alert. */
static int judge_later(int ok, X509_STORE_CTX *context)
{
    return 1;
}

/* The name TLS has for how the client proved that it has the key, or NULL if
 * it did not have to in the last handshake. */
static const char *client_signature(SSL *ssl, char *buffer, size_t size)
{
    int type, digest;
    if (!SSL_get_peer_signature_type_nid(ssl, &type) || !SSL_get_peer_signature_nid(ssl, &digest))
        return NULL;
    snprintf(buffer, size, "%s_%s", type == EVP_PKEY_RSA_PSS ? "rsa_pss_rsae" : "rsa_pkcs1", OBJ_nid2sn(digest));
    for (char *c = buffer; *c; c++)
        *c = (char)(*c >= 'A' && *c <= 'Z' ? *c - 'A' + 'a' : *c);
    return buffer;
}

/* Remembers who logged in and takes over the subject. Returns the id for the
 * cookie, valid until exit. */
static const char *create_session(char *subject)
{
    unsigned char random[SESSION_ID_SIZE / 2];
    struct session *session = calloc(1, sizeof *session);
    if (!session || RAND_bytes(random, sizeof random) != 1)
        abort();
    for (size_t i = 0; i < sizeof random; i++)
        snprintf(session->id + 2 * i, 3, "%02x", random[i]);
    session->subject = subject;
    pthread_mutex_lock(&sessions_lock);
    session->next = sessions;
    sessions = session;
    pthread_mutex_unlock(&sessions_lock);
    return session->id;
}

/* Who is behind the session cookie of this request, or NULL. To be freed. */
static char *subject_of_session(const char *request)
{
    const char *cookie = strstr(request, SESSION_COOKIE "=");
    if (!cookie)
        return NULL;
    cookie += strlen(SESSION_COOKIE "=");
    char *subject = NULL;
    pthread_mutex_lock(&sessions_lock);
    for (const struct session *s = sessions; s && !subject; s = s->next) {
        if (strncmp(cookie, s->id, SESSION_ID_SIZE) == 0)
            subject = strdup(s->subject);
    }
    pthread_mutex_unlock(&sessions_lock);
    return subject;
}

/* --- TLS -------------------------------------------------------------------- */

/* OpenSSL reports every TLS message here. The clock for the certificate starts
 * when the request for it goes out. */
static void on_tls_message(int sent, int version, int type, const void *data, size_t size, SSL *ssl, void *arg)
{
    struct connection *c = arg;
    if (!sent || type != SSL3_RT_HANDSHAKE || size == 0
        || *(const unsigned char *)data != SSL3_MT_CERTIFICATE_REQUEST)
        return;
    set_time_limit(c, options.time_limit);
    log_event(c, "certificate-requested", NULL);
}

/* After an OpenSSL call that returned `result`: waits until it is worth trying
 * again. False if this connection is finished. */
static bool wait_for_client(const struct connection *c, int result)
{
    struct pollfd socket = {.fd = SSL_get_fd(c->ssl)};
    switch (SSL_get_error(c->ssl, result)) {
    case SSL_ERROR_WANT_READ:
        socket.events = POLLIN;
        break;
    case SSL_ERROR_WANT_WRITE:
        socket.events = POLLOUT;
        break;
    default:
        return false;
    }
    const double limit = time_left(c);
    return limit > 0 && poll(&socket, 1, (int)(limit * 1000) + 1) > 0;
}

static void log_handshake(const struct connection *c, const char *kind)
{
    const X509 *certificate = SSL_get0_peer_certificate(c->ssl);
    char signature[64];
    char *subject = subject_of(certificate);
    log_event(c, "handshake",
              "kind", SSL_session_reused(c->ssl) ? "resumed" : kind,
              "version", SSL_get_version(c->ssl),
              "cipher", SSL_get_cipher_name(c->ssl),
              "signature", client_signature(c->ssl, signature, sizeof signature),
              "subject", subject,
              "verification", certificate ? X509_verify_cert_error_string(SSL_get_verify_result(c->ssl)) : NULL,
              NULL);
    free(subject);
}

static void log_failed_handshake(const struct connection *c)
{
    if (time_left(c) <= 0) {
        log_event(c, "gave-up", NULL);
        return;
    }
    const char *reason = ERR_reason_error_string(ERR_peek_last_error());
    log_event(c, "handshake-failed", "reason", reason ? reason : "the client closed the connection", NULL);
}

static bool first_handshake(struct connection *c)
{
    set_time_limit(c, PATIENCE_SECONDS);
    for (int result; (result = SSL_accept(c->ssl)) != 1;) {
        if (!wait_for_client(c, result)) {
            log_failed_handshake(c);
            return false;
        }
    }
    log_handshake(c, "first");
    return true;
}

/* A second handshake on this connection, asking for a certificate this time. */
static bool ask_for_certificate(struct connection *c)
{
    set_time_limit(c, options.time_limit);
    SSL_set_verify(c->ssl, SSL_VERIFY_PEER, judge_later);
    bool alive = SSL_renegotiate(c->ssl) == 1 && SSL_do_handshake(c->ssl) == 1; /* sends the HelloRequest */
    while (alive && SSL_renegotiate_pending(c->ssl)) {
        /* Reading is what makes OpenSSL do its part of the handshake. The
         * client has no reason to send data before it has an answer. */
        char byte;
        const int result = SSL_peek(c->ssl, &byte, 1);
        if (SSL_renegotiate_pending(c->ssl))
            alive = result <= 0 && wait_for_client(c, result);
    }
    if (!alive) {
        log_failed_handshake(c);
        return false;
    }
    log_handshake(c, "second");
    return true;
}

static SSL_CTX *create_tls(void)
{
    SSL_CTX *context = SSL_CTX_new(TLS_server_method());
    if (!context || SSL_CTX_use_certificate_chain_file(context, options.certificate) != 1
        || SSL_CTX_use_PrivateKey_file(context, options.key, SSL_FILETYPE_PEM) != 1
        || SSL_CTX_load_verify_file(context, options.client_ca) != 1)
        return NULL;

    /* The file may hold an intermediate certificate without its root. */
    X509_VERIFY_PARAM_set_flags(SSL_CTX_get0_param(context), X509_V_FLAG_PARTIAL_CHAIN);
    STACK_OF(X509_NAME) *issuers = SSL_load_client_CA_file(options.client_ca);
    if (!issuers)
        return NULL;
    SSL_CTX_set_client_CA_list(context, issuers);

    static const unsigned char id_context[] = "anaf";
    SSL_CTX_set_session_id_context(context, id_context, sizeof id_context - 1);

    if (options.tls13) {
        SSL_CTX_set_verify(context, SSL_VERIFY_PEER, judge_later);
        return SSL_CTX_set_min_proto_version(context, TLS1_3_VERSION) == 1 ? context : NULL;
    }
    /* The cipher and the curve that ANAF's server chose, and its signature
     * algorithms as far as they are for RSA. SHA-1 needs security level 0. */
    SSL_CTX_set_security_level(context, 0);
    /* Resuming a session in the second handshake would skip the certificate. */
    SSL_CTX_set_options(context, SSL_OP_NO_TICKET | SSL_OP_NO_SESSION_RESUMPTION_ON_RENEGOTIATION);
    const bool ok = SSL_CTX_set_min_proto_version(context, TLS1_2_VERSION) == 1
        && SSL_CTX_set_max_proto_version(context, TLS1_2_VERSION) == 1
        && SSL_CTX_set_cipher_list(context, "ECDHE-RSA-AES128-SHA") == 1
        && SSL_CTX_set1_groups_list(context, "P-256") == 1
        && SSL_CTX_set1_sigalgs_list(context, "RSA+SHA256:RSA+SHA384:RSA+SHA512:RSA+SHA1") == 1;
    return ok ? context : NULL;
}

/* --- HTTP ------------------------------------------------------------------- */

/* Reads up to the empty line after the headers. False if there is no further
 * request on this connection. */
static bool read_request(struct connection *c, char *request, size_t size)
{
    size_t length = 0;
    set_time_limit(c, PATIENCE_SECONDS);
    do {
        const int got = SSL_read(c->ssl, request + length, (int)(size - 1 - length));
        if (got <= 0) {
            if (!wait_for_client(c, got))
                return false;
            continue;
        }
        length += (size_t)got;
        request[length] = '\0';
    } while (length == 0 || (!strstr(request, "\r\n\r\n") && length < size - 1));
    return strstr(request, "\r\n\r\n") != NULL;
}

__attribute__((format(printf, 2, 3))) static bool send_text(struct connection *c, const char *format, ...)
{
    char text[4096];
    va_list arguments;
    va_start(arguments, format);
    const int length = vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    if (length < 0 || length >= (int)sizeof text)
        return false;
    for (int result; (result = SSL_write(c->ssl, text, length)) <= 0;) {
        if (!wait_for_client(c, result))
            return false;
    }
    return true;
}

/* Like the F5: HTTP/1.0, and the connection is over. */
static void redirect(struct connection *c, const char *path, const char *session)
{
    log_event(c, "answer", "status", "302", "location", path, NULL);
    send_text(c, "HTTP/1.0 302 Found\r\nServer: BigIP\r\nConnection: Close\r\nContent-Length: 0\r\nLocation: %s\r\n"
                 "%s%s%s\r\n",
              path, session ? "Set-Cookie: " SESSION_COOKIE "=" : "", session ? session : "",
              session ? ";path=/;secure\r\n" : "");
    SSL_shutdown(c->ssl);
}

static bool send_page(struct connection *c, const char *status, const char *type, const char *body)
{
    log_event(c, "answer", "status", status, NULL);
    return send_text(c, "HTTP/1.1 %s\r\nContent-Type: %s; charset=utf-8\r\nContent-Length: %zu\r\n"
                        "Cache-Control: no-store\r\n\r\n%s",
                     status, type, strlen(body), body);
}

static bool send_messages(struct connection *c, const char *subject)
{
    char *body = NULL;
    size_t size;
    FILE *json = open_memstream(&body, &size);
    if (!json)
        return false;
    fputs("{\"titlu\":\"Lista Mesaje disponibile din ultimele 1 zile\",\"subject\":", json);
    print_json_string(json, subject);
    fputs("}", json);
    const bool sent = fclose(json) == 0 && send_page(c, "200 OK", "application/json", body);
    free(body);
    return sent;
}

/* True if the connection stays open for another request. */
static bool answer(struct connection *c, const char *request)
{
    char path[1024];
    if (sscanf(request, "GET %1023[^? ]", path) != 1) {
        send_page(c, "400 Bad Request", "text/plain", "GET expected");
        return false;
    }
    log_event(c, "request", "path", path, NULL);

    if (strcmp(path, PROTECTED_PAGE) == 0) {
        char *subject = options.tls13 ? subject_of_client(c) : subject_of_session(request);
        const bool open = subject && send_messages(c, subject);
        if (!subject)
            redirect(c, options.tls13 ? REFUSED_PAGE : LOGIN_PAGE, NULL);
        free(subject);
        return open;
    }
    if (strcmp(path, LOGIN_PAGE) == 0 && !options.tls13) {
        if (!ask_for_certificate(c))
            return false;
        char *subject = subject_of_client(c);
        if (subject)
            redirect(c, PROTECTED_PAGE "?zile=1", create_session(subject));
        else
            redirect(c, REFUSED_PAGE, NULL);
        return false;
    }
    if (strcmp(path, REFUSED_PAGE) == 0)
        return send_page(c, "200 OK", "text/html",
                         "<!doctype html><title>Access denied</title><h1>Access denied</h1>"
                         "<p>No acceptable certificate was presented.");
    return send_page(c, "404 Not Found", "text/plain", "Not found");
}

static void *serve(void *arg)
{
    struct connection *c = arg;
    char request[16384];
    SSL_set_msg_callback(c->ssl, on_tls_message);
    SSL_set_msg_callback_arg(c->ssl, c);
    if (first_handshake(c)) {
        while (read_request(c, request, sizeof request) && answer(c, request))
            ;
    }
    close(SSL_get_fd(c->ssl));
    SSL_free(c->ssl);
    free(c);
    return NULL;
}

/* --- start -------------------------------------------------------------------- */

static void accept_connection(int listener, int number)
{
    const int client = accept4(listener, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (client < 0)
        return; /* it was gone again before we got to it */
    struct connection *c = calloc(1, sizeof *c);
    SSL *ssl = SSL_new(tls);
    pthread_t thread;
    if (c && ssl && SSL_set_fd(ssl, client) == 1) {
        *c = (struct connection){.number = number, .ssl = ssl};
        if (pthread_create(&thread, NULL, serve, c) == 0) {
            pthread_detach(thread);
            return;
        }
    }
    fputs("anaf-simulator: out of resources, connection dropped\n", stderr);
    SSL_free(ssl);
    free(c);
    close(client);
}

/* Listens on 127.0.0.1 and stores the port in options. */
static int listen_on_loopback(void)
{
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_port = htons((uint16_t)options.port),
                                  .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t size = sizeof address;
    const int listener = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    const int on = 1;
    if (listener < 0 || setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on) != 0
        || bind(listener, (struct sockaddr *)&address, size) != 0 || listen(listener, 16) != 0
        || getsockname(listener, (struct sockaddr *)&address, &size) != 0) {
        perror("anaf-simulator: cannot listen");
        return -1;
    }
    options.port = ntohs(address.sin_port);
    return listener;
}

/* The ready file appears complete or not at all. */
static bool announce(void)
{
    char text[128];
    snprintf(text, sizeof text, "{\"root\":\"https://127.0.0.1:%d\"}\n", options.port);
    fputs(text, stdout);
    fflush(stdout);
    if (!options.ready_file)
        return true;
    char *temporary;
    if (asprintf(&temporary, "%s.tmp", options.ready_file) < 0)
        return false;
    FILE *file = fopen(temporary, "w");
    const bool ok = file && fputs(text, file) >= 0 && fclose(file) == 0
        && rename(temporary, options.ready_file) == 0;
    if (!ok)
        perror("anaf-simulator: cannot write the ready file");
    free(temporary);
    return ok;
}

_Noreturn static void usage(void)
{
    fputs("usage: anaf-simulator --cert FILE --key FILE --client-ca FILE [OPTION...]\n"
          "\n"
          "  --cert, --key FILE   the server's certificate chain and key, PEM\n"
          "  --client-ca FILE     issuers of the certificates it accepts, PEM; their\n"
          "                       names are sent to the browser\n"
          "  --port N             default: any free port\n"
          "  --tls13              TLS 1.3 only, asks for the certificate at once\n"
          "  --time-limit SECONDS how long it waits for the certificate (180)\n"
          "  --log FILE           append the log there instead of writing it to stderr\n"
          "  --ready-file FILE    written once it listens: {\"root\":\"https://127.0.0.1:N\"}\n",
          stderr);
    exit(2);
}

static double parse_number(const char *text)
{
    char *end;
    const double number = strtod(text, &end);
    if (end == text || *end || number < 0)
        usage();
    return number;
}

static void parse_options(int argc, char **argv)
{
    static const struct option known[] = {
        {"cert", required_argument, NULL, 'c'},       {"key", required_argument, NULL, 'k'},
        {"client-ca", required_argument, NULL, 'a'},  {"port", required_argument, NULL, 'p'},
        {"tls13", no_argument, NULL, '3'},            {"time-limit", required_argument, NULL, 't'},
        {"log", required_argument, NULL, 'l'},        {"ready-file", required_argument, NULL, 'r'},
        {NULL, 0, NULL, 0},
    };
    for (int option; (option = getopt_long(argc, argv, "", known, NULL)) != -1;) {
        switch (option) {
        case 'c': options.certificate = optarg; break;
        case 'k': options.key = optarg; break;
        case 'a': options.client_ca = optarg; break;
        case 'p': options.port = (int)parse_number(optarg); break;
        case '3': options.tls13 = true; break;
        case 't': options.time_limit = parse_number(optarg); break;
        case 'l': options.log = optarg; break;
        case 'r': options.ready_file = optarg; break;
        default: usage();
        }
    }
    if (optind != argc || !options.certificate || !options.key || !options.client_ca)
        usage();
}

int main(int argc, char **argv)
{
    parse_options(argc, argv);
    log_file = options.log ? fopen(options.log, "ae") : stderr;
    if (!log_file) {
        perror("anaf-simulator: cannot open the log");
        return 1;
    }
    tls = create_tls();
    if (!tls) {
        ERR_print_errors_fp(stderr);
        return 1;
    }
    signal(SIGPIPE, SIG_IGN);
    sigset_t stop;
    sigemptyset(&stop);
    sigaddset(&stop, SIGINT);
    sigaddset(&stop, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &stop, NULL);

    struct pollfd events[] = {{.fd = listen_on_loopback(), .events = POLLIN},
                              {.fd = signalfd(-1, &stop, SFD_CLOEXEC), .events = POLLIN}};
    if (events[0].fd < 0 || events[1].fd < 0 || !announce())
        return 1;
    for (int number = 1; events[1].revents == 0;) {
        if (poll(events, 2, -1) > 0 && events[0].revents != 0)
            accept_connection(events[0].fd, number++);
    }
    return 0;
}
