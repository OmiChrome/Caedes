// A test window: window ID, with the title `ID window` or $TITLE. Prints `PASTE CHORD <TEXT>` when Ctrl+V or
// Ctrl+Shift+V reaches it, and `close` when it is asked to close, which ends it.
#define _GNU_SOURCE
#include "xdg-shell.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

enum { W = 300, H = 200 };
static struct wl_compositor *comp;
static struct wl_shm *shm;
static struct xdg_wm_base *base;
static struct wl_surface *surface;
static struct wl_buffer *pixels;
static struct wl_display *dpy;
static struct wl_seat *seat;
static struct wl_data_device_manager *copies;
static struct wl_data_offer *copied;
static struct xkb_state *keys;

static void read_keymap(int fd, uint32_t size) {
    char *text = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    struct xkb_context *all = xkb_context_new(0);
    keys = xkb_state_new(xkb_keymap_new_from_string(all, text, XKB_KEYMAP_FORMAT_TEXT_V1, 0));
    munmap(text, size);
    close(fd);
}
static bool holds(const char *mod) { return xkb_state_mod_name_is_active(keys, mod, XKB_STATE_MODS_EFFECTIVE) > 0; }

static void paste(void) {
    char text[4096] = "";
    size_t n = 0;
    ssize_t got = 0;
    int ends[2];
    if (copied && !pipe(ends)) {
        wl_data_offer_receive(copied, "text/plain;charset=utf-8", ends[1]);
        close(ends[1]);
        wl_display_flush(dpy);
        while ((got = read(ends[0], text + n, sizeof text - 1 - n)) > 0) n += got;
        close(ends[0]);
    }
    printf("PASTE %s <%s>\n", holds(XKB_MOD_NAME_SHIFT) ? "Ctrl+Shift+V" : "Ctrl+V", text);
}

// Takes every event of every object.
static int on_event(const void *u, void *o, uint32_t op, const struct wl_message *event, union wl_argument *a) {
    (void)u, (void)op;
    if (!strcmp(event->name, "global")) {
        if (!strcmp(a[1].s, "wl_compositor")) comp = wl_registry_bind(o, a[0].u, &wl_compositor_interface, 4);
        if (!strcmp(a[1].s, "wl_shm")) shm = wl_registry_bind(o, a[0].u, &wl_shm_interface, 1);
        if (!strcmp(a[1].s, "xdg_wm_base")) base = wl_registry_bind(o, a[0].u, &xdg_wm_base_interface, 1);
        if (!strcmp(a[1].s, "wl_seat")) seat = wl_registry_bind(o, a[0].u, &wl_seat_interface, 5);
        if (!strcmp(a[1].s, "wl_data_device_manager")) copies = wl_registry_bind(o, a[0].u, &wl_data_device_manager_interface, 3);
    }
    if (!strcmp(event->name, "ping")) xdg_wm_base_pong(o, a[0].u);
    if (!strcmp(event->name, "configure") && !strcmp(event->signature, "u")) { // xdg_surface
        xdg_surface_ack_configure(o, a[0].u);
        wl_surface_attach(surface, pixels, 0, 0);
        wl_surface_commit(surface);
    }
    if (!strcmp(event->name, "close")) {
        puts("close");
        exit(0);
    }
    if (!strcmp(event->name, "keymap")) read_keymap(a[1].h, a[2].u);
    if (!strcmp(event->name, "modifiers")) xkb_state_update_mask(keys, a[1].u, a[2].u, a[3].u, 0, 0, a[4].u);
    if (!strcmp(event->name, "key") && a[3].u && holds(XKB_MOD_NAME_CTRL)) {
        xkb_keysym_t key = xkb_state_key_get_one_sym(keys, a[2].u + 8);
        if (key == XKB_KEY_v || key == XKB_KEY_V) paste();
    }
    if (!strcmp(event->name, "selection")) {
        if (copied) wl_data_offer_destroy(copied);
        copied = (struct wl_data_offer *)a[0].o;
    }
    return 0;
}
static void listen_to(void *o) { wl_proxy_add_dispatcher(o, on_event, NULL, NULL); }

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    dpy = wl_display_connect(NULL);
    if (argc != 2 || !dpy) return 2;
    listen_to(wl_display_get_registry(dpy));
    wl_display_roundtrip(dpy);
    int fd = memfd_create("pixels", MFD_CLOEXEC);
    if (!comp || !shm || !base || !seat || !copies || fd < 0 || ftruncate(fd, W * H * 4)) return 3;
    pixels = wl_shm_pool_create_buffer(wl_shm_create_pool(shm, fd, W * H * 4), 0, W, H, W * 4, WL_SHM_FORMAT_XRGB8888);
    surface = wl_compositor_create_surface(comp);
    struct xdg_surface *x = xdg_wm_base_get_xdg_surface(base, surface);
    struct xdg_toplevel *top = xdg_surface_get_toplevel(x);
    listen_to(base);
    listen_to(x);
    listen_to(top);
    char text[128];
    snprintf(text, sizeof text, "%s window", argv[1]);
    xdg_toplevel_set_title(top, getenv("TITLE") ? getenv("TITLE") : text);
    xdg_toplevel_set_app_id(top, argv[1]);
    listen_to(wl_seat_get_keyboard(seat));
    listen_to(wl_data_device_manager_get_data_device(copies, seat));
    wl_surface_commit(surface);
    while (wl_display_dispatch(dpy) >= 0) {}
}
