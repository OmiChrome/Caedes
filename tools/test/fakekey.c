// Presses keys and moves the pointer in KWin, through org_kde_kwin_fake_input. For tests only.
//
//   type TEXT             any text, whatever the layout
//   key COMBO             such as meta+space; down COMBO, up COMBO: only half of it
//   move X Y              in logical pixels; click presses the left button; scroll N, down is positive
//   sleep MS, delay MS    pause once, or after every event (8)
#include <linux/input-event-codes.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-client.h>
#include <wchar.h>
#include <xkbcommon/xkbcommon.h>
#include "fake-input-client.h"

static struct org_kde_kwin_fake_input *input;
static struct wl_display *dpy;
static struct xkb_keymap *us;
static int delay_ms = 8;

static void die(const char *what, const char *about) {
    fprintf(stderr, "fakekey: %s %s\n", what, about);
    exit(2);
}
static void on_global(void *d, struct wl_registry *r, uint32_t name, const char *type, uint32_t version) {
    (void)d;
    if (!strcmp(type, org_kde_kwin_fake_input_interface.name) && version >= 6)
        input = wl_registry_bind(r, name, &org_kde_kwin_fake_input_interface, 6);
}
static void on_remove(void *d, struct wl_registry *r, uint32_t name) { (void)d, (void)r, (void)name; }
static void sent(void) {
    if (wl_display_roundtrip(dpy) < 0) die("KWin", "dropped us");
    usleep(delay_ms * 1000);
}

// The position of a key on a US keyboard.
static uint32_t position(const char *name) {
    static const char *const others[][2] = {{"ctrl", "Control_L"}, {"alt", "Alt_L"}, {"shift", "Shift_L"}, {"meta", "Super_L"},
        {"enter", "Return"}, {"pageup", "Prior"}, {"pagedown", "Next"}};
    for (size_t i = 0; i < sizeof others / sizeof *others; i++)
        if (!strcmp(name, others[i][0])) name = others[i][1];
    xkb_keysym_t want = xkb_keysym_from_name(name, XKB_KEYSYM_CASE_INSENSITIVE);
    for (xkb_keycode_t k = xkb_keymap_min_keycode(us); want && k <= xkb_keymap_max_keycode(us); k++) {
        const xkb_keysym_t *made;
        if (xkb_keymap_key_get_syms_by_level(us, k, 0, 0, &made) == 1 && *made == want) return k - 8;
    }
    die("unknown key", name);
    return 0;
}
static void combo(const char *spec, int press, int release) {
    char text[128];
    uint32_t keys[8];
    int n = 0;
    snprintf(text, sizeof text, "%s", spec);
    for (char *p = strtok(text, "+"); p && n < 8; p = strtok(NULL, "+")) keys[n++] = position(p);
    for (int i = 0; press && i < n; i++) org_kde_kwin_fake_input_keyboard_key(input, keys[i], 1), sent();
    for (int i = n; release && i-- > 0;) org_kde_kwin_fake_input_keyboard_key(input, keys[i], 0), sent();
}
static void type(const char *text) {
    wchar_t c;
    for (int n; (n = mbtowc(&c, text, MB_CUR_MAX)) > 0; text += n)
        for (int press = 1; press >= 0; press--) org_kde_kwin_fake_input_keyboard_keysym(input, xkb_utf32_to_keysym(c), press), sent();
    if (*text) die("not UTF-8:", text);
}

int main(int argc, char **argv) {
    static const struct wl_registry_listener on_registry = {on_global, on_remove};
    setlocale(LC_ALL, "C.UTF-8");
    us = xkb_keymap_new_from_names(xkb_context_new(0), &(struct xkb_rule_names){.layout = "us"}, 0);
    if (!us || !(dpy = wl_display_connect(NULL))) die("no", "Wayland");
    wl_registry_add_listener(wl_display_get_registry(dpy), &on_registry, NULL);
    wl_display_roundtrip(dpy);
    if (!input) die("KWin does not offer", "fake input");
    org_kde_kwin_fake_input_authenticate(input, "fakekey", "automated test input");
    sent();
    for (int i = 1; i < argc; i++) {
        const char *what = argv[i];
        if (!strcmp(what, "click")) {
            for (int press = 1; press >= 0; press--) org_kde_kwin_fake_input_button(input, BTN_LEFT, press), sent();
            continue;
        }
        const char *with = ++i < argc ? argv[i] : (die("something is missing after", what), "");
        if (!strcmp(what, "type")) type(with);
        else if (!strcmp(what, "key")) combo(with, 1, 1);
        else if (!strcmp(what, "down")) combo(with, 1, 0);
        else if (!strcmp(what, "up")) combo(with, 0, 1);
        else if (!strcmp(what, "sleep")) usleep(atoi(with) * 1000);
        else if (!strcmp(what, "delay")) delay_ms = atoi(with);
        else if (!strcmp(what, "scroll")) org_kde_kwin_fake_input_axis(input, 0, wl_fixed_from_int(atoi(with) * 15)), sent();
        else if (!strcmp(what, "move") && ++i < argc) {
            org_kde_kwin_fake_input_pointer_motion_absolute(input, wl_fixed_from_double(atof(with)), wl_fixed_from_double(atof(argv[i])));
            sent();
        } else die("unknown command", what);
    }
}
