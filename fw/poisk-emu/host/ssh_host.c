/* Poisk-1 emulator: SSH client, see ssh_host.h. */
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#include "ssh_host.h"

#ifndef HAVE_LIBSSH
#include <stddef.h>

SshHost *ssh_host_open(const char *dir, const char *host, uint16_t port, const char *user,
                       const char *pass, uint8_t cols, uint8_t rows) { return NULL; }
void ssh_host_close(SshHost *s) { }
void ssh_host_status(SshHost *s, int *state, int *err, uint32_t *avail) { }
uint16_t ssh_host_recv(SshHost *s, uint8_t *buf, uint16_t len) { return 0; }
uint16_t ssh_host_send(SshHost *s, const uint8_t *buf, uint16_t len) { return 0; }
int ssh_host_key(SshHost *s, int op, char *fp, uint8_t *status) { return SVC_E_NOFUNC; }
void ssh_host_wait(SshHost *s, int ms) { }

#else

#include <netdb.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <libssh/libssh.h>

#define RING 65536u             /* power of two */
#define DIRLEN 512

typedef struct Ring { uint8_t b[RING]; uint32_t rd, wr; } Ring;

struct SshHost {
    pthread_mutex_t m;
    pthread_cond_t  cv;
    int      refs;              /* owner + thread */
    int      cancel;            /* the owner closed the handle */
    int      state, err;
    int      decision;          /* SVC_KEYOP_ACCEPT / REJECT, 0 = none yet */
    uint8_t  keyst;
    int      keyok;             /* fp and keyst are set */
    char     fp[SVC_INFO_SIZE];
    Ring     in, out;
    char     dir[DIRLEN], host[SVC_HOST_MAX + 1], user[SVC_USER_MAX + 1], pass[SVC_SSHPASS_MAX + 1];
    uint16_t port;
    uint8_t  cols, rows;
};

static pthread_mutex_t g_known = PTHREAD_MUTEX_INITIALIZER;

static void wipe(void *p, size_t n)
{
    volatile uint8_t *v = p;
    while (n--) *v++ = 0;
}

static void unref(SshHost *s)           /* called with s->m held; releases it */
{
    int last = --s->refs == 0;
    pthread_mutex_unlock(&s->m);
    if (!last) return;
    pthread_cond_destroy(&s->cv);
    pthread_mutex_destroy(&s->m);
    wipe(s, sizeof *s);
    free(s);
}

static void set_state(SshHost *s, int state, int err)
{
    pthread_mutex_lock(&s->m);
    s->state = state;
    s->err = err;
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->m);
}

static int cancelled(SshHost *s)
{
    pthread_mutex_lock(&s->m);
    int c = s->cancel;
    pthread_mutex_unlock(&s->m);
    return c;
}

/* ---------- known server keys: lines "host port SHA256:..." ---------- */

static uint8_t known_find(const SshHost *s)
{
    char path[DIRLEN + 32], line[512], host[SVC_HOST_MAX + 1], fp[SVC_INFO_SIZE];
    unsigned port;
    uint8_t r = SVC_KEY_NEW;
    snprintf(path, sizeof path, "%s/known_hosts", s->dir);
    pthread_mutex_lock(&g_known);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f))
        if (sscanf(line, "%255s %u %63s", host, &port, fp) == 3 && !strcasecmp(host, s->host) && port == s->port)
            r = strcmp(fp, s->fp) ? SVC_KEY_CHANGED : SVC_KEY_KNOWN;
    if (f) fclose(f);
    pthread_mutex_unlock(&g_known);
    return r;
}

/* Replace the server's line. Returns 0 if it could not be saved. */
static int known_save(const SshHost *s)
{
    char path[DIRLEN + 32], tmp[DIRLEN + 32], line[512], host[SVC_HOST_MAX + 1];
    unsigned port;
    snprintf(path, sizeof path, "%s/known_hosts", s->dir);
    snprintf(tmp, sizeof tmp, "%s/known_hosts.new", s->dir);
    pthread_mutex_lock(&g_known);
    mkdir(s->dir, 0700);
    FILE *o = fopen(tmp, "w"), *f = fopen(path, "r");
    int ok = o != NULL;
    while (ok && f && fgets(line, sizeof line, f))
        if (!(sscanf(line, "%255s %u", host, &port) == 2 && !strcasecmp(host, s->host) && port == s->port))
            ok = fputs(line, o) >= 0;
    if (ok) ok = fprintf(o, "%s %u %s\n", s->host, (unsigned)s->port, s->fp) > 0;
    if (f) fclose(f);
    if (o && fclose(o)) ok = 0;
    if (ok) ok = rename(tmp, path) == 0;
    pthread_mutex_unlock(&g_known);
    return ok;
}

/* ---------- the connection thread ---------- */

static int check_key(SshHost *s, ssh_session ses)
{
    ssh_key key = NULL;
    unsigned char *hash = NULL;
    size_t hl = 0;
    char fp[SVC_INFO_SIZE] = "";
    if (ssh_get_server_publickey(ses, &key) != SSH_OK) return SVC_E_HOSTKEY;
    if (ssh_get_publickey_hash(key, SSH_PUBLICKEY_HASH_SHA256, &hash, &hl) == SSH_OK) {
        char *t = ssh_get_fingerprint_hash(SSH_PUBLICKEY_HASH_SHA256, hash, hl);
        if (t) snprintf(fp, sizeof fp, "%s", t);
        ssh_string_free_char(t);
        ssh_clean_pubkey_hash(&hash);
    }
    ssh_key_free(key);
    if (!fp[0]) return SVC_E_HOSTKEY;

    pthread_mutex_lock(&s->m);
    memcpy(s->fp, fp, sizeof fp);
    s->keyst = known_find(s);
    s->keyok = 1;
    int ask = s->keyst != SVC_KEY_KNOWN, d = SVC_KEYOP_ACCEPT;
    if (ask) {
        s->state = SVC_ST_HOSTKEY;
        pthread_cond_broadcast(&s->cv);
        while (!s->decision && !s->cancel) pthread_cond_wait(&s->cv, &s->m);
        d = s->cancel ? SVC_KEYOP_REJECT : s->decision;
        if (d == SVC_KEYOP_ACCEPT) s->state = SVC_ST_CONNECT;
    }
    pthread_mutex_unlock(&s->m);
    if (d != SVC_KEYOP_ACCEPT) return SVC_E_HOSTKEY;
    if (ask && !known_save(s)) fprintf(stderr, "services: cannot save %s/known_hosts\n", s->dir);
    return SVC_OK;
}

static int login(SshHost *s, ssh_session ses)
{
    int r = ssh_userauth_none(ses, NULL);
    if (r == SSH_AUTH_SUCCESS) return SVC_OK;
    if (r == SSH_AUTH_ERROR) return SVC_E_CLOSED;
    int how = ssh_userauth_list(ses, NULL);
    if (!s->pass[0]) {
        char path[DIRLEN + 32];
        ssh_key key = NULL;
        snprintf(path, sizeof path, "%s/id_ed25519", s->dir);
        if (ssh_pki_import_privkey_file(path, NULL, NULL, NULL, &key) != SSH_OK) return SVC_E_AUTH;
        r = ssh_userauth_publickey(ses, NULL, key);
        ssh_key_free(key);
        return r == SSH_AUTH_SUCCESS ? SVC_OK : SVC_E_AUTH;
    }
    if (how & SSH_AUTH_METHOD_PASSWORD) {
        r = ssh_userauth_password(ses, NULL, s->pass);
        if (r == SSH_AUTH_SUCCESS) return SVC_OK;
    }
    if (how & SSH_AUTH_METHOD_INTERACTIVE) {
        /* PAM servers ask for the password this way; answer hidden prompts once */
        int sent = 0;
        while ((r = ssh_userauth_kbdint(ses, NULL, NULL)) == SSH_AUTH_INFO) {
            int n = ssh_userauth_kbdint_getnprompts(ses);
            for (int i = 0; i < n; i++) {
                char echo = 1;
                ssh_userauth_kbdint_getprompt(ses, (unsigned)i, &echo);
                if (echo || sent) return SVC_E_AUTH;
                if (ssh_userauth_kbdint_setanswer(ses, (unsigned)i, s->pass) < 0) return SVC_E_AUTH;
                sent = 1;
            }
        }
        if (r == SSH_AUTH_SUCCESS) return SVC_OK;
    }
    return SVC_E_AUTH;
}

static void relay(SshHost *s, ssh_channel ch)
{
    uint8_t buf[4096];
    for (;;) {
        uint32_t room, n = 0;
        pthread_mutex_lock(&s->m);
        int stop = s->cancel;
        room = RING - (s->in.wr - s->in.rd);
        while (n < sizeof buf && s->out.rd != s->out.wr) buf[n++] = s->out.b[s->out.rd++ & (RING - 1)];
        pthread_mutex_unlock(&s->m);
        if (stop) return;
        if (n && ssh_channel_write(ch, buf, n) < 0) { set_state(s, SVC_ST_ERROR, SVC_E_CLOSED); return; }
        if (!room) { usleep(5000); continue; }
        int got = ssh_channel_read_timeout(ch, buf, room < sizeof buf ? room : sizeof buf, 0, n ? 1 : 10);
        if (got > 0) {
            pthread_mutex_lock(&s->m);
            for (int i = 0; i < got; i++) s->in.b[s->in.wr++ & (RING - 1)] = buf[i];
            pthread_cond_broadcast(&s->cv);
            pthread_mutex_unlock(&s->m);
        } else if (got < 0 && got != SSH_AGAIN) {
            set_state(s, SVC_ST_ERROR, SVC_E_CLOSED);
            return;
        } else if (ssh_channel_is_eof(ch) || ssh_channel_is_closed(ch)) {
            set_state(s, SVC_ST_EOF, 0);
            return;
        }
    }
}

static int run(SshHost *s, ssh_session ses, ssh_channel *ch)
{
    struct addrinfo *ai = NULL;
    int off = 0, e;
    unsigned port = s->port;
    long tmo = 20;
    if (getaddrinfo(s->host, NULL, NULL, &ai)) return SVC_E_DNS;
    freeaddrinfo(ai);
    ssh_options_set(ses, SSH_OPTIONS_PROCESS_CONFIG, &off);
    ssh_options_set(ses, SSH_OPTIONS_SSH_DIR, s->dir);
    ssh_options_set(ses, SSH_OPTIONS_HOST, s->host);
    ssh_options_set(ses, SSH_OPTIONS_PORT, &port);
    ssh_options_set(ses, SSH_OPTIONS_USER, s->user);
    ssh_options_set(ses, SSH_OPTIONS_TIMEOUT, &tmo);
    if (cancelled(s)) return SVC_E_CLOSED;
    if (ssh_connect(ses) != SSH_OK) {
        if (getenv("POISK_SVC_DEBUG")) fprintf(stderr, "services: ssh: %s\n", ssh_get_error(ses));
        return SVC_E_REFUSED;
    }
    if ((e = check_key(s, ses)) != SVC_OK) return e;
    e = login(s, ses);
    wipe(s->pass, sizeof s->pass);
    if (e) return e;
    if (!(*ch = ssh_channel_new(ses))) return SVC_E_NOMEM;
    if (ssh_channel_open_session(*ch) != SSH_OK ||
        ssh_channel_request_pty_size(*ch, "vt100", s->cols, s->rows) != SSH_OK ||
        ssh_channel_request_shell(*ch) != SSH_OK) return SVC_E_CLOSED;
    set_state(s, SVC_ST_OPEN, 0);
    relay(s, *ch);
    return SVC_OK;
}

static void *thread(void *arg)
{
    SshHost *s = arg;
    ssh_session ses = ssh_new();
    ssh_channel ch = NULL;
    int e = ses ? run(s, ses, &ch) : SVC_E_NOMEM;
    if (e) set_state(s, SVC_ST_ERROR, e);
    if (ch) ssh_channel_free(ch);
    if (ses) { ssh_disconnect(ses); ssh_free(ses); }
    pthread_mutex_lock(&s->m);
    wipe(s->pass, sizeof s->pass);
    unref(s);
    return NULL;
}

/* ---------- called by the services ---------- */

SshHost *ssh_host_open(const char *dir, const char *host, uint16_t port, const char *user,
                       const char *pass, uint8_t cols, uint8_t rows)
{
    pthread_t th;
    pthread_attr_t at;
    SshHost *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    snprintf(s->dir, sizeof s->dir, "%s", dir);
    snprintf(s->host, sizeof s->host, "%s", host);
    snprintf(s->user, sizeof s->user, "%s", user);
    snprintf(s->pass, sizeof s->pass, "%s", pass);
    s->port = port;
    s->cols = cols;
    s->rows = rows;
    s->state = SVC_ST_CONNECT;
    s->refs = 2;
    pthread_mutex_init(&s->m, NULL);
    pthread_cond_init(&s->cv, NULL);
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    int r = pthread_create(&th, &at, thread, s);
    pthread_attr_destroy(&at);
    if (r) {
        wipe(s, sizeof *s);
        free(s);
        return NULL;
    }
    return s;
}

void ssh_host_close(SshHost *s)
{
    pthread_mutex_lock(&s->m);
    s->cancel = 1;
    pthread_cond_broadcast(&s->cv);
    unref(s);
}

void ssh_host_status(SshHost *s, int *state, int *err, uint32_t *avail)
{
    pthread_mutex_lock(&s->m);
    *state = s->state;
    *err = s->err;
    *avail = s->in.wr - s->in.rd;
    pthread_mutex_unlock(&s->m);
}

uint16_t ssh_host_recv(SshHost *s, uint8_t *buf, uint16_t len)
{
    uint16_t n = 0;
    pthread_mutex_lock(&s->m);
    while (n < len && s->in.rd != s->in.wr) buf[n++] = s->in.b[s->in.rd++ & (RING - 1)];
    pthread_mutex_unlock(&s->m);
    return n;
}

uint16_t ssh_host_send(SshHost *s, const uint8_t *buf, uint16_t len)
{
    uint16_t n = 0;
    pthread_mutex_lock(&s->m);
    if (s->state == SVC_ST_OPEN)
        while (n < len && s->out.wr - s->out.rd < RING) s->out.b[s->out.wr++ & (RING - 1)] = buf[n++];
    pthread_mutex_unlock(&s->m);
    return n;
}

int ssh_host_key(SshHost *s, int op, char *fp, uint8_t *status)
{
    int e = SVC_OK;
    pthread_mutex_lock(&s->m);
    if (op == SVC_KEYOP_READ) {
        if (!s->keyok) e = SVC_E_NOTREADY;
        else {
            memcpy(fp, s->fp, SVC_INFO_SIZE);
            *status = s->keyst;
        }
    } else if (s->state != SVC_ST_HOSTKEY || s->decision) {
        e = SVC_E_NOTREADY;
    } else {
        s->decision = op;
        pthread_cond_broadcast(&s->cv);
    }
    pthread_mutex_unlock(&s->m);
    return e;
}

void ssh_host_wait(SshHost *s, int ms)
{
    struct timeval tv;
    struct timespec ts;
    gettimeofday(&tv, NULL);
    long us = tv.tv_usec + (long)ms * 1000;
    ts.tv_sec = tv.tv_sec + us / 1000000;
    ts.tv_nsec = us % 1000000 * 1000;
    pthread_mutex_lock(&s->m);
    int was = s->state;
    while (s->in.rd == s->in.wr && s->state == was && (was == SVC_ST_CONNECT || was == SVC_ST_OPEN))
        if (pthread_cond_timedwait(&s->cv, &s->m, &ts)) break;
    pthread_mutex_unlock(&s->m);
}

#endif
