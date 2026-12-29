#pragma once
// What the C files of this package offer each other.
#include <stdbool.h>
#include <stdint.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

// loop.c
uint64_t cae_mono_ns(void);
bool cae_text(char *out, size_t cap, const uint8_t *s, size_t n);  // a C string; false if empty, too long or with a zero inside

// wayland.c, which owns the connection
int32_t cae_wl_connect(void);
struct wl_display *cae_wl_display(void);
struct wl_registry *cae_wl_registry(void);
struct wl_seat *cae_wl_seat(void);
struct xkb_keymap *cae_wl_keymap(uint32_t *layout);
// Listen to the compositor until `done` says so (0), or for `ms` (1). -1: the connection is gone.
int cae_wl_hear(int ms, bool (*done)(void));
bool cae_wl_no_mods(void);
bool cae_wl_left(void);

// clip.c and paste.c: a global that has appeared, and the end of the connection
void cae_clip_seen(struct wl_registry *r, uint32_t name, const char *iface);
void cae_clip_lost(void);
void cae_paste_seen(uint32_t name, const char *iface, uint32_t version);
void cae_paste_lost(void);
