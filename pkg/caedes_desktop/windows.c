// The window list of KWin, over a Wayland connection of its own that lives for one question only.
// It is never kept: the manager can't be told to be quiet, so every title change would reach us, and
// events nobody reads would fill the compositor's buffers.
#define _GNU_SOURCE
#include "protocols/plasma-window-management.h"
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>

// One question, everything in it included, ends within LIMIT_MS.
enum { LIMIT_MS = 200, MAX_WINDOWS = 1000, MAX_DESKTOPS = 32, ID = 48, VERSION = 17 };
// Same numbers as `reason` in windows.blood.
enum { NO_DISPLAY = 1, NOT_OFFERED, SILENT, CLOSED, NO_MEMORY, NO_WINDOW, NO_DESKTOP };
enum { FOCUS = 1, CLOSE, SEND };

struct win {
    struct org_kde_plasma_window *o;
    uint32_t state, pid, place;
    int desks;
    bool known, gone;
    char uuid[ID], app[256], title[512], desk[MAX_DESKTOPS][ID];
};
// Sits in one mapping, of which only the pages in use take memory, and which goes back as a whole.
static struct job {
    struct wl_display *dpy;
    struct wl_registry *reg;
    struct wl_callback *cb;
    struct org_kde_plasma_window_management *man;
    struct org_kde_plasma_stacking_order *order;
    struct timespec from;
    const char *want; // act on this window only, or NULL for all
    uint32_t name, version, place;
    int n;
    bool done;
    struct win w[MAX_WINDOWS];
} *job;

// ---- what the compositor tells ----
// One function for each kind of object takes all its events, and leaves out those it has no use for.
#define EVENTS(f) static int f(const void *u, void *o, uint32_t op, const struct wl_message *event, union wl_argument *a)
#define IS(text) (!strcmp(event->name, text))
#define LISTEN(o, f, data) wl_proxy_add_dispatcher((struct wl_proxy *)(o), f, NULL, data)

// As much of `s` as fits, without half a letter at the end.
static void keep(char *out, size_t cap, const char *s) {
    size_t n = strnlen(s, cap);
    if (n == cap) {
        n--;
        while (n && (s[n] & 0xc0) == 0x80) n--;
    }
    memcpy(out, s, n);
    out[n] = 0;
}
static int desk_at(const struct win *w, const char *id) {
    int i = 0;
    while (i < w->desks && strcmp(w->desk[i], id)) i++;
    return i;
}
EVENTS(on_window) {
    (void)u, (void)op;
    struct win *w = wl_proxy_get_user_data(o);
    if (IS("title_changed")) keep(w->title, sizeof w->title, a[0].s);
    if (IS("app_id_changed")) keep(w->app, sizeof w->app, a[0].s);
    if (IS("state_changed")) w->state = a[0].u;
    if (IS("pid_changed")) w->pid = a[0].u;
    if (IS("initial_state")) w->known = true;
    if (IS("unmapped")) w->gone = true;
    if (IS("virtual_desktop_entered") && strlen(a[0].s) < ID && w->desks < MAX_DESKTOPS && desk_at(w, a[0].s) == w->desks)
        strcpy(w->desk[w->desks++], a[0].s);
    if (IS("virtual_desktop_left")) {
        int i = desk_at(w, a[0].s);
        if (i < w->desks && i != --w->desks) strcpy(w->desk[i], w->desk[w->desks]);
    }
    return 0;
}
// The window with this id, asked about if it is new. NULL for one we don't want.
static struct win *find(const char *uuid) {
    size_t n = strnlen(uuid, ID);
    if (!n || n == ID || (job->want && strcmp(job->want, uuid))) return NULL;
    for (int i = 0; i < job->n; i++)
        if (!strcmp(job->w[i].uuid, uuid)) return &job->w[i];
    if (job->n == MAX_WINDOWS) return NULL;
    struct win *w = &job->w[job->n];
    w->o = org_kde_plasma_window_management_get_window_by_uuid(job->man, uuid);
    if (!w->o) return NULL;
    memcpy(w->uuid, uuid, n);
    LISTEN(w->o, on_window, w);
    job->n++;
    return w;
}
EVENTS(on_manager) {
    (void)u, (void)o, (void)op;
    if (IS("window_with_uuid")) find(a[1].s);
    return 0;
}
EVENTS(on_order) { // from the bottom up
    (void)u, (void)o, (void)op;
    struct win *w = IS("window") ? find(a[0].s) : NULL;
    if (w) w->place = ++job->place;
    if (IS("done")) {
        org_kde_plasma_stacking_order_destroy(job->order);
        job->order = NULL;
    }
    return 0;
}
EVENTS(on_registry) {
    (void)u, (void)o, (void)op;
    if (IS("global") && !strcmp(a[1].s, org_kde_plasma_window_management_interface.name)) {
        job->name = a[0].u;
        job->version = a[2].u;
    }
    return 0;
}
EVENTS(on_done) {
    (void)u, (void)o, (void)op, (void)event, (void)a;
    job->done = true;
    return 0;
}

// ---- one question ----
static int left_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    int64_t gone = (now.tv_sec - job->from.tv_sec) * 1000 + (now.tv_nsec - job->from.tv_nsec) / 1000000;
    return gone < LIMIT_MS ? (int)(LIMIT_MS - gone) : 0;
}
// Sends what is waiting and hears everything the compositor has to say to it.
static int ask(void) {
    job->done = false;
    job->cb = wl_display_sync(job->dpy);
    if (!job->cb) return NO_MEMORY;
    LISTEN(job->cb, on_done, NULL);
    int code = 0;
    while (!code && !job->done) {
        if (wl_display_prepare_read(job->dpy)) {
            if (wl_display_dispatch_pending(job->dpy) < 0) code = CLOSED;
            continue;
        }
        // Not wl_display_roundtrip, which waits for as long as the compositor likes. What we send always
        // fits the socket's buffer.
        struct pollfd p = { .fd = wl_display_get_fd(job->dpy), .events = POLLIN };
        int left = left_ms();
        wl_display_flush(job->dpy);
        if (left && poll(&p, 1, left) > 0) {
            if (wl_display_read_events(job->dpy) < 0) code = CLOSED;
        } else {
            wl_display_cancel_read(job->dpy);
        }
        if (!left) code = SILENT;
        if (!code && wl_display_dispatch_pending(job->dpy) < 0) code = CLOSED;
    }
    wl_callback_destroy(job->cb);
    return code;
}
static void finish(void) {
    if (!job) return;
    // Disconnecting frees no proxy. Destroying the manager is only local: the protocol has no request for it.
    for (int i = 0; i < job->n; i++) org_kde_plasma_window_destroy(job->w[i].o);
    if (job->order) org_kde_plasma_stacking_order_destroy(job->order);
    if (job->man) org_kde_plasma_window_management_destroy(job->man);
    if (job->reg) wl_registry_destroy(job->reg);
    if (job->dpy) wl_display_disconnect(job->dpy);
    munmap(job, sizeof *job);
    job = NULL;
}
// Connects and hears about every window, or only about `want`.
static int learn(const char *want) {
    finish();
    void *at = mmap(NULL, sizeof *job, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (at == MAP_FAILED) return NO_MEMORY;
    job = at;
    job->want = want;
    clock_gettime(CLOCK_MONOTONIC, &job->from);
    if (!(job->dpy = wl_display_connect(NULL))) return NO_DISPLAY;
    if (!(job->reg = wl_display_get_registry(job->dpy))) return NO_MEMORY;
    LISTEN(job->reg, on_registry, NULL);
    int code = ask();
    if (code) return code;
    // Windows have had ids that last since version 13. Before 17 the list has no order.
    if (job->version < 13) return NOT_OFFERED;
    uint32_t version = job->version < VERSION ? job->version : VERSION;
    job->man = wl_registry_bind(job->reg, job->name, &org_kde_plasma_window_management_interface, version);
    if (!job->man) return NO_MEMORY;
    LISTEN(job->man, on_manager, NULL);
    if (!want && version >= 17) {
        if (!(job->order = org_kde_plasma_window_management_get_stacking_order(job->man))) return NO_MEMORY;
        LISTEN(job->order, on_order, NULL);
    }
    // First their ids, then what each one is.
    code = ask();
    return code ? code : ask();
}

// ---- for Blood ----
static size_t put(char *out, size_t at, const char *s, char end) {
    size_t n = strlen(s);
    if (out) {
        memcpy(out + at, s, n);
        out[at + n] = end;
    }
    return at + n + 1;
}
// For each window but our own: id, program, title, state, place and desktops, each ended by a zero byte.
static size_t write_out(char *out) {
    size_t at = 0;
    char number[12];
    for (int i = 0; i < job->n; i++) {
        const struct win *w = &job->w[i];
        if (!w->known || w->gone || w->pid == (uint32_t)getpid()) continue;
        at = put(out, at, w->uuid, 0);
        at = put(out, at, w->app, 0);
        at = put(out, at, w->title, 0);
        snprintf(number, sizeof number, "%u", w->state);
        at = put(out, at, number, 0);
        snprintf(number, sizeof number, "%u", w->place);
        at = put(out, at, number, 0);
        for (int k = 0; k < w->desks; k++) at = put(out, at, w->desk[k], k + 1 < w->desks ? ' ' : 0);
        if (!w->desks) at = put(out, at, "", 0);
    }
    return at;
}
// Size of the list, which waits for cae_win_take, or a reason as a negative number.
int64_t cae_win_list(void) {
    int code = learn(NULL);
    if (!code) return write_out(NULL);
    finish();
    return -code;
}
void cae_win_take(char *out, size_t n) {
    if (job && n && write_out(NULL) == n) write_out(out);
    finish();
}
// `uuid` and `space` end with a zero byte. 0 or a reason.
int32_t cae_win_act(const char *uuid, size_t un, int32_t what, const char *space, size_t sn) {
    if (!un || uuid[un - 1] || !sn || space[sn - 1]) return NO_WINDOW;
    int code = learn(uuid);
    if (!code && (!job->n || !job->w[0].known || job->w[0].gone)) code = NO_WINDOW;
    if (code) {
        finish();
        return code;
    }
    struct win *w = &job->w[0];
    // Restores a minimised window and goes to its desktop too.
    uint32_t active = ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_ACTIVE;
    if (what == FOCUS) org_kde_plasma_window_set_state(w->o, active, active);
    if (what == CLOSE) org_kde_plasma_window_close(w->o);
    if (what == SEND) org_kde_plasma_window_request_enter_virtual_desktop(w->o, space);
    code = ask();
    if (!code && what == SEND) {
        // A window that leaves its last desktop is shown on all of them, so it must have arrived first.
        if (desk_at(w, space) == w->desks) code = NO_DESKTOP;
        for (int i = 0; !code && i < w->desks; i++)
            if (strcmp(w->desk[i], space)) org_kde_plasma_window_request_leave_virtual_desktop(w->o, w->desk[i]);
        if (!code) code = ask();
    }
    finish();
    return code;
}
