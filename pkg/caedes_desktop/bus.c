// D-Bus through sd-bus: the session bus, and the system bus while it is needed. No product logic.
// Blood can't store callbacks, so what arrives becomes a record, which cae_bus_next hands over.
//
// Requests and records are words: texts each ended by a zero byte, numbers written in decimal.
//   Request: destination, path, interface, member, signature, body
//   Record:  kind, bus, token, member or name of the error, signature, body
//   Body: one word for each value. An array starts with its length, a variant with its signature.
//   Token: the id of the match for a signal, the tag of the request for an answer.
#define _GNU_SOURCE
#include "bus.h"
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/timerfd.h>
#include <time.h>

enum { SIGNAL = 1, REPLY, ERROR, GONE, WAKE, PICKED };
enum { NBUS = 2, NMATCH = 4, RECORD_MAX = 1 << 20 };

static sd_bus *bus[NBUS];
static sd_bus_slot *matches[NMATCH]; // by id, on the session bus
static char *record;                 // the one that waits to be taken
static size_t record_size;
static int epfd = -1, timer = -1;
static uint64_t wake_at = UINT64_MAX; // CLOCK_MONOTONIC in microseconds, as in sd-bus

sd_bus *cae_bus_session(void) { return bus[0]; }

// ---- from messages to words ----
static void put(FILE *f, const char *s) {
    fputs(s ? s : "", f);
    fputc(0, f);
}
static void put_number(FILE *f, int64_t n) {
    fprintf(f, "%lld", (long long)n);
    fputc(0, f);
}
// One value. 1: written, 0: the end of the container, less than 0: an error.
static int put_value(FILE *f, sd_bus_message *m) {
    char type;
    const char *inner, *text;
    int r = sd_bus_message_peek_type(m, &type, &inner);
    if (r <= 0) return r;
    if (ftell(f) > RECORD_MAX) return -ENOBUFS;
    if (strchr("sog", type)) {
        r = sd_bus_message_read_basic(m, type, &text);
        if (r > 0) put(f, text);
        return r;
    }
    if (strchr("biux", type)) {
        int64_t n = 0;
        r = sd_bus_message_read_basic(m, type, &n);
        put_number(f, type == 'i' ? (int32_t)n : n);
        return r;
    }
    if (!strchr("arev", type)) return -EINVAL; // nothing we listen to has any other
    if ((r = sd_bus_message_enter_container(m, type, inner)) < 0) return r;
    long start = ftell(f), end;
    int count = 0;
    if (type == 'v') put(f, inner);
    if (type == 'a') fprintf(f, "%010d%c", 0, 0);
    while ((r = put_value(f, m)) > 0) count++;
    if (r < 0) return r;
    if (type == 'a') {
        end = ftell(f);
        fseek(f, start, SEEK_SET);
        fprintf(f, "%010d", count);
        fseek(f, end, SEEK_SET);
    }
    r = sd_bus_message_exit_container(m);
    return r < 0 ? r : 1;
}
// The body is that of `m`, or else just `text`. sd-bus is told to handle one message at a time, and
// at most one of our callbacks wants it, so there is never a second record.
static void keep(int kind, int h, uint32_t token, const char *name, const char *text, sd_bus_message *m) {
    char *p;
    size_t n;
    int r = 0;
    FILE *f = record ? NULL : open_memstream(&p, &n);
    if (!f) return;
    put_number(f, kind);
    put_number(f, h);
    put_number(f, token);
    put(f, name);
    put(f, m ? sd_bus_message_get_signature(m, 1) : "s");
    if (!m) put(f, text);
    while (m && (r = put_value(f, m)) > 0) {}
    if (fclose(f)) r = -ENOMEM;
    if (r >= 0) {
        record = p;
        record_size = n;
        return;
    }
    free(p);
    if (kind == REPLY) keep(ERROR, h, token, "", "the answer made no sense", NULL);
}
static void keep_answer(int h, uint32_t token, sd_bus_message *m) {
    const sd_bus_error *e = sd_bus_message_get_error(m);
    if (e) keep(ERROR, h, token, e->name, e->message, NULL);
    else keep(REPLY, h, token, "", NULL, m);
}

// ---- from words to messages ----
typedef struct { const char *p, *end; } Words;

static const char *next_word(Words *w) {
    const char *s = w->p, *z = memchr(s, 0, w->end - s);
    if (z) w->p = z + 1;
    return z ? s : NULL;
}
// Length of the first type in `s`. Whether it makes sense is checked by sd-bus.
static size_t type_len(const char *s) {
    size_t n = strspn(s, "a");
    int depth = 0;
    while (s[n]) {
        depth += (s[n] == '(') - (s[n] == ')');
        n++;
        if (depth <= 0) break;
    }
    return n;
}
static int fill(sd_bus_message *m, const char *sig, Words *w) {
    for (size_t len; *sig; sig += len) {
        char type = *sig, inner[32] = "";
        const char *s = "";
        int r, times = 1;
        len = type_len(sig);
        if (len > sizeof inner) return -EINVAL;
        if (type != '(' && !(s = next_word(w))) return -EINVAL;
        if (type == '(' || type == 'a' || type == 'v') {
            if (type != 'v') memcpy(inner, sig + 1, type == '(' ? len - 2 : len - 1);
            if (type == 'a') times = atoi(s);
            r = sd_bus_message_open_container(m, type == '(' ? 'r' : type, type == 'v' ? s : inner);
            while (r >= 0 && times-- > 0) r = fill(m, type == 'v' ? s : inner, w);
            if (r >= 0) r = sd_bus_message_close_container(m);
        } else if (type == 's') {
            r = sd_bus_message_append_basic(m, type, s);
        } else {
            int32_t n = atoi(s); // b i u
            r = sd_bus_message_append_basic(m, type, &n);
        }
        if (r < 0) return r;
    }
    return 0;
}
static int new_request(int h, const uint8_t *p, size_t n, sd_bus_message **m) {
    Words w = { (const char *)p, (const char *)p + n };
    const char *head[5];
    for (int i = 0; i < 5; i++)
        if (!(head[i] = next_word(&w))) return -EINVAL;
    if (!bus[h]) return -ENOTCONN;
    int r = sd_bus_message_new_method_call(bus[h], m, head[0], head[1], head[2], head[3]);
    if (r >= 0) r = fill(*m, head[4], &w);
    return r >= 0 && w.p != w.end ? -EINVAL : r;
}

// ---- callbacks ----
static void *pack(int h, uint32_t id) { return (void *)((uintptr_t)h << 32 | id); }

static int on_signal(sd_bus_message *m, void *id, sd_bus_error *e) {
    (void)e;
    // The bus daemon applies match rules to broadcasts only. One sent straight to us could be forged by
    // any program, and nobody we listen to does that.
    if (!sd_bus_message_get_destination(m)) keep(SIGNAL, 0, (uintptr_t)id, sd_bus_message_get_member(m), NULL, m);
    return 0;
}
static int on_reply(sd_bus_message *m, void *who, sd_bus_error *e) {
    (void)e;
    keep_answer((uintptr_t)who >> 32, (uint32_t)(uintptr_t)who, m);
    return 1;
}
void cae_bus_picked(int entry) { keep(PICKED, 0, entry, "", "", NULL); }

// ---- for Blood: 0 or a negative errno, unless noted ----
// Readable when cae_bus_next has something to do, on either bus or for a timeout. Quiet when idle.
int cae_bus_fd(void) {
    if (epfd >= 0) return epfd;
    epfd = epoll_create1(EPOLL_CLOEXEC);
    timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    struct epoll_event e = { .events = EPOLLIN };
    epoll_ctl(epfd, EPOLL_CTL_ADD, timer, &e);
    return epfd;
}
static void settle(void) {
    uint64_t at = wake_at, t;
    for (int h = 0; h < NBUS; h++) {
        if (!bus[h]) continue;
        int fd = sd_bus_get_fd(bus[h]);
        struct epoll_event e = { .events = sd_bus_get_events(bus[h]) };
        // A closed descriptor leaves the set by itself.
        if (epoll_ctl(epfd, EPOLL_CTL_MOD, fd, &e)) epoll_ctl(epfd, EPOLL_CTL_ADD, fd, &e);
        if (sd_bus_get_timeout(bus[h], &t) >= 0 && t < at) at = t;
    }
    struct itimerspec s = {0}; // which stops it
    if (at != UINT64_MAX) {
        s.it_value.tv_sec = at / 1000000;
        s.it_value.tv_nsec = at % 1000000 * 1000 + 1; // 0 would stop it too
    }
    timerfd_settime(timer, TFD_TIMER_ABSTIME, &s, NULL);
}
static uint64_t now_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000ull + t.tv_nsec / 1000;
}
// Sends one WAKE record after `ms`.
void cae_bus_wake(int ms) { wake_at = now_us() + ms * 1000ull; }

void cae_bus_close(int h) {
    if (h == 0) for (int i = 0; i < NMATCH; i++) matches[i] = sd_bus_slot_unref(matches[i]);
    bus[h] = sd_bus_close_unref(bus[h]);
}
int cae_bus_open(int h) { // 0: session, 1: system
    cae_bus_close(h);
    int r = h ? sd_bus_open_system(&bus[h]) : sd_bus_open_user(&bus[h]);
    if (r >= 0) r = sd_bus_set_method_call_timeout(bus[h], 5000000);
    return r < 0 ? r : 0;
}
// Size of the next record, for cae_bus_take. 0: nothing is left, and cae_bus_fd tells when there is.
// A bus that went away is closed, and told once as GONE.
int64_t cae_bus_next(void) {
    for (int h = 0; h < NBUS; h++) {
        int r = 0;
        while (bus[h] && !record && (r = sd_bus_process(bus[h], NULL)) > 0) {}
        if (r < 0 && !record) {
            cae_bus_close(h);
            keep(GONE, h, 0, "", "", NULL);
        }
    }
    if (!record && now_us() >= wake_at) {
        wake_at = UINT64_MAX;
        keep(WAKE, 0, 0, "", "", NULL);
    }
    if (!record) settle();
    return record ? (int64_t)record_size : 0;
}
void cae_bus_take(uint8_t *out, size_t n) {
    if (record && n == record_size) memcpy(out, record, n);
    free(record);
    record = NULL;
}
// Waits up to `ms` for the answer. Returns the size of its record, for cae_bus_take.
int64_t cae_bus_call(int h, const uint8_t *p, size_t n, int ms) {
    sd_bus_message *m = NULL, *reply = NULL;
    sd_bus_error e = SD_BUS_ERROR_NULL;
    int r = new_request(h, p, n, &m);
    if (r >= 0) r = sd_bus_call(bus[h], m, ms * 1000ull, &e, &reply);
    if (r >= 0) keep_answer(h, 0, reply);
    else if (sd_bus_error_is_set(&e)) keep(ERROR, h, 0, e.name, e.message, NULL);
    sd_bus_error_free(&e);
    sd_bus_message_unref(m);
    sd_bus_message_unref(reply);
    return record ? (int64_t)record_size : r < 0 ? r : -ENOMEM;
}
// A REPLY or ERROR record with this tag follows within `ms` (0: 5 s). Tag 0: no answer is wanted.
int cae_bus_send(int h, const uint8_t *p, size_t n, uint32_t tag, int ms) {
    sd_bus_message *m = NULL;
    int r = new_request(h, p, n, &m);
    if (r >= 0 && tag) r = sd_bus_call_async(bus[h], NULL, m, on_reply, pack(h, tag), ms * 1000ull);
    if (r >= 0 && !tag) r = sd_bus_send(bus[h], m, NULL);
    sd_bus_message_unref(m);
    return r < 0 ? r : 0;
}
// Signals that fit `rule`, a text with its zero byte, arrive with the token `id`, in place of those before.
int cae_bus_match(const uint8_t *rule, size_t n, uint32_t id) {
    if (!bus[0]) return -ENOTCONN;
    if (id >= NMATCH || !n || rule[n - 1]) return -EINVAL;
    matches[id] = sd_bus_slot_unref(matches[id]);
    int r = sd_bus_add_match(bus[0], &matches[id], (const char *)rule, on_signal, pack(0, id));
    return r < 0 ? r : 0;
}
