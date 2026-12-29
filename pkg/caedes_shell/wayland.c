// The thin Wayland and xkbcommon layer: surfaces, pixel buffers, input, clean reconnects.
// It knows nothing about launchers. Blood pulls events from it and hands it finished pixels.
#define _GNU_SOURCE
#include <errno.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/timerfd.h>
#include <unistd.h>
#include "shell.h"
#include "protocols/cursor-shape-v1.h"
#include "protocols/ext-background-effect-v1.h"
#include "protocols/fractional-scale-v1.h"
#include "protocols/keyboard-shortcuts-inhibit-unstable-v1.h"
#include "protocols/presentation-time.h"
#include "protocols/single-pixel-buffer-v1.h"
#include "protocols/viewporter.h"
#include "protocols/wlr-layer-shell-unstable-v1.h"
#include "protocols/xdg-activation-v1.h"

// `translate` in shell.blood reads these numbers.
enum { KEY = 1, MOVE, CLICK, SCROLL, PAINT, LOST, GONE };
enum { HELD = 16 };
enum { MARGIN = 40, SHADOW_DIV = 8, RING = 64, SHOW_MS = 2000 };

// Same layout as `cae.shell.RawEvent`.
struct event { uint32_t kind; int32_t x, y; uint32_t mods, sym, latin; uint8_t text[8]; };

int32_t cae_wl_blurs(void);
static void draw_shadow(void);

static struct {
  struct wl_display *dpy;
  struct wl_registry *reg;
  struct wl_compositor *comp;
  struct wl_subcompositor *subcomp;
  struct wl_shm *shm;
  struct wl_seat *seat;
  struct zwlr_layer_shell_v1 *layer;
  struct wp_viewporter *viewporter;
  struct wp_fractional_scale_manager_v1 *fractional;
  struct wp_cursor_shape_manager_v1 *cursors;
  struct wp_single_pixel_buffer_manager_v1 *pixel;
  struct zwp_keyboard_shortcuts_inhibit_manager_v1 *inhibit;
  struct xdg_activation_v1 *activation;
  struct ext_background_effect_manager_v1 *effects;
  bool can_blur;
  struct wp_presentation *presentation;
  struct wl_keyboard *keyboard;
  struct wl_pointer *pointer;
  uint32_t serial;

  // The panel: a root surface that carries the soft shadow, and the panel itself on top of it.
  struct wl_surface *root, *panel, *dim;
  struct wl_subsurface *sub;
  struct zwlr_layer_surface_v1 *root_layer, *dim_layer;
  struct wp_viewport *root_view, *panel_view, *dim_view;
  struct wp_fractional_scale_v1 *root_scale;
  struct zwp_keyboard_shortcuts_inhibitor_v1 *inhibitor;
  struct ext_background_effect_surface_v1 *blur;
  int32_t glass;  // the radius of the corners, 0 for a solid panel
  struct wl_buffer *dim_buf;  // made, not yet attached
  bool configured, dim_configured, focused, on_panel, held, closed, want_paint;
  bool sway, insisted;  // insisted: Sway holds the keyboard for us, and moving it about is no reason to close
  uint64_t up_ns;       // when the panel went up, or a keyboard appeared after that; 0 while it is not up
  bool had_keys;        // the keyboard has been on the panel since it went up
  bool entered;  // the keyboard is on one of our surfaces, also one that is being destroyed
  int32_t w, h;  // design units
  int32_t room_w, room_h;  // of the whole screen, 0 before the first opening
  int32_t scale120;
  // KWin keeps a buffer until another replaces it, so changes need a second one. It is made only
  // when something changes while the panel is open.
  struct slot { struct wl_buffer *buf; uint32_t *px; size_t len; bool busy; } slot[2];
  int cur;            // the slot `cae_wl_begin` handed out last
  int32_t bw, bh;     // real pixels
  int32_t mx, my;     // the pointer
  int64_t scrolled;   // less than a pixel, so not yet told; in 1/30720 px

  struct xkb_context *xkb;
  struct xkb_keymap *keymap;
  struct xkb_state *state;
  int repeat_fd, rate, delay;
  uint32_t repeat_key;

  struct event ring[RING];
  unsigned head, tail;
} g = {.repeat_fd = -1, .scale120 = 120, .rate = 25, .delay = 600};

static struct event *push(uint32_t kind) {
  struct event *e = &g.ring[g.head];
  g.head = (g.head + 1) % RING;
  if (g.head == g.tail) g.tail = (g.tail + 1) % RING;  // full: drop the oldest
  *e = (struct event){.kind = kind};
  return e;
}
// The newest event if it is of this kind, so that a burst becomes one, or a new one.
static struct event *again(uint32_t kind) {
  struct event *last = &g.ring[(g.head + RING - 1) % RING];
  return g.head != g.tail && last->kind == kind ? last : push(kind);
}

// ---- keyboard

// Bits: 1 Ctrl, 2 Alt, 4 Shift, 8 Meta.
static uint32_t mods_now(enum xkb_state_component which) {
  static const char *const names[] = {XKB_MOD_NAME_CTRL, XKB_MOD_NAME_ALT, XKB_MOD_NAME_SHIFT, XKB_MOD_NAME_LOGO};
  uint32_t m = 0;
  for (int i = 0; g.state && i < 4; i++)
    if (xkb_state_mod_name_is_active(g.state, names[i], which) > 0) m |= 1u << i;
  return m;
}

static void press(uint32_t key, bool held) {
  if (!g.state) return;
  xkb_keycode_t code = key + 8;
  struct event *e = push(KEY);
  e->mods = mods_now(XKB_STATE_MODS_EFFECTIVE) | (held ? HELD : 0);
  e->sym = xkb_state_key_get_one_sym(g.state, code);
  // The Latin letter on this key in any layout, so Ctrl+B works on a Cyrillic or Greek layout.
  for (xkb_layout_index_t l = 0; l < xkb_keymap_num_layouts_for_key(g.keymap, code) && !e->latin; l++) {
    const xkb_keysym_t *syms;
    if (xkb_keymap_key_get_syms_by_level(g.keymap, code, l, 0, &syms) > 0 && syms[0] > 32 && syms[0] < 127)
      e->latin = syms[0];
  }
  xkb_state_key_get_utf8(g.state, code, (char *)e->text, sizeof e->text);
  if (e->text[0] < 32 || e->text[0] == 127) e->text[0] = 0;
}

static void repeat_arm(bool on) {
  struct itimerspec t = {0};
  if (on && g.rate > 0) {
    t.it_value = (struct timespec){g.delay / 1000, (long)(g.delay % 1000) * 1000000 + 1};
    t.it_interval = g.rate == 1 ? (struct timespec){1, 0} : (struct timespec){0, 1000000000L / g.rate};
  }
  if (g.repeat_fd >= 0) timerfd_settime(g.repeat_fd, 0, &t, NULL);
}

static void kb_keymap(void *d, struct wl_keyboard *k, uint32_t format, int32_t fd, uint32_t size) {
  (void)d; (void)k;
  char *map = format == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 ? mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED;
  close(fd);
  if (map == MAP_FAILED) return;
  if (!g.xkb) g.xkb = xkb_context_new(XKB_CONTEXT_NO_DEFAULT_INCLUDES);
  struct xkb_keymap *m = g.xkb ? xkb_keymap_new_from_string(g.xkb, map, XKB_KEYMAP_FORMAT_TEXT_V1, 0) : NULL;
  munmap(map, size);
  if (!m) return;
  xkb_state_unref(g.state);
  xkb_keymap_unref(g.keymap);
  g.keymap = m;
  g.state = xkb_state_new(m);
}
static void kb_enter(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *f, struct wl_array *keys) {
  (void)d; (void)k; (void)keys;
  g.serial = s;
  g.entered = true;
  g.had_keys = g.root != NULL;
  if (f && f == g.root) g.focused = true;
}
static void kb_leave(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *f) {
  (void)d; (void)k; (void)s; (void)f;
  repeat_arm(false);
  if (g.focused && g.root && !g.insisted) push(LOST);
  g.entered = g.focused = false;
}
static void kb_key(void *d, struct wl_keyboard *k, uint32_t s, uint32_t t, uint32_t key, uint32_t st) {
  (void)d; (void)k; (void)t;
  g.serial = s;
  if (st == WL_KEYBOARD_KEY_STATE_RELEASED && key == g.repeat_key) repeat_arm(false);
  if (st != WL_KEYBOARD_KEY_STATE_PRESSED || !g.focused) return;
  press(key, false);
  if (g.keymap && xkb_keymap_key_repeats(g.keymap, key + 8)) {
    g.repeat_key = key;
    repeat_arm(true);
  }
}
static void kb_mods(void *d, struct wl_keyboard *k, uint32_t s, uint32_t dep, uint32_t lat, uint32_t lock, uint32_t grp) {
  (void)d; (void)k; (void)s;
  if (g.state) xkb_state_update_mask(g.state, dep, lat, lock, 0, 0, grp);
}
static void kb_repeat(void *d, struct wl_keyboard *k, int32_t rate, int32_t delay) {
  (void)d; (void)k;
  g.rate = rate;
  g.delay = delay;
}
static const struct wl_keyboard_listener kb_l = {kb_keymap, kb_enter, kb_leave, kb_key, kb_mods, kb_repeat};

// ---- pointer

static void pt_at(wl_fixed_t x, wl_fixed_t y) {
  g.mx = (int32_t)((int64_t)x * g.scale120 / 120 / 256);
  g.my = (int32_t)((int64_t)y * g.scale120 / 120 / 256);
}
static void pt_enter(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *f, wl_fixed_t x, wl_fixed_t y) {
  (void)d;
  g.on_panel = f && f == g.panel;
  g.scrolled = 0;
  if (g.cursors) {
    struct wp_cursor_shape_device_v1 *c = wp_cursor_shape_manager_v1_get_pointer(g.cursors, p);
    wp_cursor_shape_device_v1_set_shape(c, s, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
    wp_cursor_shape_device_v1_destroy(c);
  }
  // No move event: a panel that opens under a resting pointer must not change the selection.
  if (g.on_panel) pt_at(x, y);
}
static void pt_leave(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *f) {
  (void)d; (void)p; (void)s; (void)f;
  g.on_panel = false;
}
static void pt_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y) {
  (void)d; (void)p; (void)t;
  if (!g.on_panel) return;
  int32_t ox = g.mx, oy = g.my;
  pt_at(x, y);
  if (ox == g.mx && oy == g.my) return;
  struct event *e = again(MOVE);
  e->x = g.mx;
  e->y = g.my;
}
static void pt_button(void *d, struct wl_pointer *p, uint32_t s, uint32_t t, uint32_t b, uint32_t st) {
  (void)d; (void)p; (void)t;
  g.serial = s;
  if (st != WL_POINTER_BUTTON_STATE_PRESSED) return;
  if (!g.on_panel) push(LOST);
  if (!g.on_panel || b != BTN_LEFT) return;
  struct event *e = push(CLICK);
  e->x = g.mx;
  e->y = g.my;
}
static void pt_axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t axis, wl_fixed_t v) {
  (void)d; (void)p; (void)t;
  if (axis != WL_POINTER_AXIS_VERTICAL_SCROLL || !g.on_panel) return;
  // A slow touchpad sends steps of less than a pixel.
  g.scrolled += (int64_t)v * g.scale120;
  int64_t whole = g.scrolled / (120 * 256);
  g.scrolled -= whole * (120 * 256);
  if (whole) again(SCROLL)->y += (int32_t)whole;
}
// Version 4 of the seat has no other pointer events.
static const struct wl_pointer_listener pt_l = {
    .enter = pt_enter, .leave = pt_leave, .motion = pt_motion, .button = pt_button, .axis = pt_axis};

static void seat_caps(void *d, struct wl_seat *s, uint32_t caps) {
  (void)d;
  bool kb = caps & WL_SEAT_CAPABILITY_KEYBOARD, pt = caps & WL_SEAT_CAPABILITY_POINTER;
  if (kb && !g.keyboard && g.up_ns) g.up_ns = cae_mono_ns();
  if (kb && !g.keyboard) wl_keyboard_add_listener(g.keyboard = wl_seat_get_keyboard(s), &kb_l, NULL);
  if (pt && !g.pointer) wl_pointer_add_listener(g.pointer = wl_seat_get_pointer(s), &pt_l, NULL);
  if (!kb && g.keyboard) {
    wl_keyboard_release(g.keyboard);
    g.keyboard = NULL;
    repeat_arm(false);
  }
  if (!pt && g.pointer) {
    wl_pointer_release(g.pointer);
    g.pointer = NULL;
  }
}
static void seat_name(void *d, struct wl_seat *s, const char *n) { (void)d; (void)s; (void)n; }
static const struct wl_seat_listener seat_l = {seat_caps, seat_name};

// ---- globals

static void effects_can(void *d, struct ext_background_effect_manager_v1 *m, uint32_t what) {
  (void)d; (void)m;
  bool can = what & EXT_BACKGROUND_EFFECT_MANAGER_V1_CAPABILITY_BLUR;
  bool other = can != g.can_blur;
  g.can_blur = can;
  if (!other || !g.root || !g.configured) return;
  draw_shadow();
  if (!g.held) wl_surface_commit(g.root);
  push(PAINT);
}
static const struct ext_background_effect_manager_v1_listener effects_l = {effects_can};

static void reg_add(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v) {
  (void)d;
#define BIND(field, iface, max) \
  if (!g.field && !strcmp(i, iface##_interface.name)) g.field = wl_registry_bind(r, n, &iface##_interface, v < max ? v : max)
  BIND(comp, wl_compositor, 4);
  BIND(subcomp, wl_subcompositor, 1);
  BIND(shm, wl_shm, 1);
  BIND(layer, zwlr_layer_shell_v1, 4);
  BIND(viewporter, wp_viewporter, 1);
  BIND(fractional, wp_fractional_scale_manager_v1, 1);
  BIND(cursors, wp_cursor_shape_manager_v1, 1);
  BIND(pixel, wp_single_pixel_buffer_manager_v1, 1);
  BIND(presentation, wp_presentation, 1);
  BIND(inhibit, zwp_keyboard_shortcuts_inhibit_manager_v1, 1);
  BIND(activation, xdg_activation_v1, 1);
  bool had_effects = g.effects;
  BIND(effects, ext_background_effect_manager_v1, 1);
  if (g.effects && !had_effects) ext_background_effect_manager_v1_add_listener(g.effects, &effects_l, NULL);
  bool had = g.seat;
  BIND(seat, wl_seat, 4);
#undef BIND
  if (g.seat && !had) wl_seat_add_listener(g.seat, &seat_l, NULL);
  cae_clip_seen(r, n, i);
  cae_paste_seen(n, i, v);
}
static void reg_del(void *d, struct wl_registry *r, uint32_t n) { (void)d; (void)r; (void)n; }
static const struct wl_registry_listener reg_l = {reg_add, reg_del};

// ---- buffers and surfaces

static void buf_release(void *d, struct wl_buffer *b) {
  (void)b;
  ((struct slot *)d)->busy = false;
  if (g.want_paint) push(PAINT);
  g.want_paint = false;
}
static const struct wl_buffer_listener buf_l = {buf_release};
static void once_release(void *d, struct wl_buffer *b) { (void)d; wl_buffer_destroy(b); }
static const struct wl_buffer_listener once_l = {once_release};

static void *shm_buffer(int32_t w, int32_t h, struct wl_buffer **out, size_t *len) {
  *len = (size_t)w * (size_t)h * 4;
  int fd = memfd_create("caedes", MFD_CLOEXEC | MFD_ALLOW_SEALING);
  if (fd < 0) return NULL;
  void *p = ftruncate(fd, (off_t)*len) ? MAP_FAILED : mmap(NULL, *len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (p != MAP_FAILED) {
    struct wl_shm_pool *pool = wl_shm_create_pool(g.shm, fd, (int32_t)*len);
    *out = wl_shm_pool_create_buffer(pool, 0, w, h, w * 4, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
  }
  close(fd);
  return p == MAP_FAILED ? NULL : p;
}
static void drop_buffers(void) {
  for (int i = 0; i < 2; i++) {
    if (g.slot[i].buf) wl_buffer_destroy(g.slot[i].buf);
    if (g.slot[i].px) munmap(g.slot[i].px, g.slot[i].len);
  }
  memset(g.slot, 0, sizeof g.slot);
  g.bw = g.bh = 0;
  g.want_paint = false;
}

// The shadow is blurry, so an eighth of the resolution is enough: about 30 KB instead of 2.7 MB.
static void draw_shadow(void) {
  int32_t w = (g.w + 2 * MARGIN) / SHADOW_DIV, h = (g.h + 2 * MARGIN) / SHADOW_DIV;
  struct wl_buffer *b;
  size_t len;
  uint32_t *p = shm_buffer(w, h, &b, &len);
  if (!p) return;
  const float m = (float)MARGIN / SHADOW_DIV;
  for (int32_t y = 0; y < h; y++)
    for (int32_t x = 0; x < w; x++) {
      float fx = (float)x + 0.5f, fy = (float)y + 0.5f;
      float dx = fx < m ? m - fx : fx > (float)w - m ? fx - ((float)w - m) : 0;
      float top = m + 1.0f, bottom = (float)h - m + 1.0f;  // the light comes from above
      float dy = fy < top ? top - fy : fy > bottom ? fy - bottom : 0;
      float t = 1.0f - (dx * dx + dy * dy) / (m * m);
      // Glass must not darken by its own shadow.
      if (cae_wl_blurs() && dx == 0 && fy > m && fy < (float)h - m) t = 0;
      p[y * w + x] = t > 0 ? (uint32_t)(t * t * 0.45f * 255.0f) << 24 : 0;
    }
  munmap(p, len);
  wl_buffer_add_listener(b, &once_l, NULL);
  wl_surface_attach(g.root, b, 0, 0);
  wl_surface_damage_buffer(g.root, 0, 0, w, h);
}

static int32_t real(int32_t v) { return (v * g.scale120 + 60) / 120; }

static void fs_scale(void *d, struct wp_fractional_scale_v1 *f, uint32_t s) {
  (void)d; (void)f;
  if (s < 60 || s > 960 || (int32_t)s == g.scale120) return;
  g.scale120 = (int32_t)s;
  if (!g.configured) return;
  drop_buffers();
  push(PAINT);
}
static const struct wp_fractional_scale_v1_listener fs_l = {fs_scale};

static void ls_conf(void *d, struct zwlr_layer_surface_v1 *s, uint32_t serial, uint32_t w, uint32_t h) {
  (void)d;
  zwlr_layer_surface_v1_ack_configure(s, serial);
  if (s != g.dim_layer) {
    g.configured = true;
    return;
  }
  if (g.dim_configured && !g.held && (g.room_w != (int32_t)w || g.room_h != (int32_t)h)) push(PAINT);
  g.room_w = (int32_t)w;
  g.room_h = (int32_t)h;
  wp_viewport_set_destination(g.dim_view, w ? (int32_t)w : 1, h ? (int32_t)h : 1);
  if (g.dim_configured && !g.held) wl_surface_commit(g.dim);
  g.dim_configured = true;
}
// The compositor took the panel away, for example with its screen. `cae_wl_wait` cleans up.
static void ls_closed(void *d, struct zwlr_layer_surface_v1 *s) {
  (void)d;
  if (s == g.root_layer) g.closed = true;
}
static const struct zwlr_layer_surface_v1_listener ls_l = {ls_conf, ls_closed};

// While a new shortcut is being typed, keys that other programs own must reach us as well.
void cae_wl_grab(int32_t on) {
  if (on && !g.inhibitor && g.inhibit && g.root && g.seat) {
    g.inhibitor = zwp_keyboard_shortcuts_inhibit_manager_v1_inhibit_shortcuts(g.inhibit, g.root, g.seat);
  } else if (!on && g.inhibitor) {
    zwp_keyboard_shortcuts_inhibitor_v1_destroy(g.inhibitor);
    g.inhibitor = NULL;
  }
}

void cae_wl_hide(void) {
  repeat_arm(false);
  g.up_ns = 0;
  g.configured = g.dim_configured = g.focused = g.on_panel = g.closed = g.insisted = g.had_keys = false;
  if (!g.dpy) return;
  cae_wl_grab(0);
#define DROP(field, destroy) if (g.field) { destroy(g.field); g.field = NULL; }
  DROP(blur, ext_background_effect_surface_v1_destroy)
  DROP(root_scale, wp_fractional_scale_v1_destroy)
  DROP(panel_view, wp_viewport_destroy)
  DROP(root_view, wp_viewport_destroy)
  DROP(sub, wl_subsurface_destroy)
  DROP(panel, wl_surface_destroy)
  DROP(root_layer, zwlr_layer_surface_v1_destroy)
  DROP(root, wl_surface_destroy)
  DROP(dim_view, wp_viewport_destroy)
  DROP(dim_layer, zwlr_layer_surface_v1_destroy)
  DROP(dim, wl_surface_destroy)
  DROP(dim_buf, wl_buffer_destroy)
#undef DROP
  drop_buffers();
  wl_display_flush(g.dpy);
}

// ---- the connection

// Forget a dead connection. Everything can be made again by the next `cae_wl_connect`.
static void lost_display(void) {
  cae_wl_hide();  // its requests go nowhere, but free what they are for
  cae_clip_lost();
  cae_paste_lost();
  void *all[] = {g.keyboard, g.pointer, g.seat, g.comp, g.subcomp, g.shm, g.layer, g.viewporter, g.fractional,
                 g.cursors, g.pixel, g.inhibit, g.activation, g.presentation, g.effects, g.reg};
  for (size_t i = 0; i < sizeof all / sizeof *all; i++)
    if (all[i]) wl_proxy_destroy(all[i]);
  xkb_state_unref(g.state);
  xkb_keymap_unref(g.keymap);
  xkb_context_unref(g.xkb);
  wl_display_disconnect(g.dpy);
  int fd = g.repeat_fd;
  int32_t scale = g.scale120;
  memset(&g, 0, sizeof g);
  g.repeat_fd = fd;
  g.scale120 = scale;
  g.rate = 25;
  g.delay = 600;
  push(GONE);
}

// 0 connected, 1 no display, 2 a needed protocol is missing.
int32_t cae_wl_connect(void) {
  if (g.dpy) return 0;
  if (!(g.dpy = wl_display_connect(NULL))) return 1;
  if (g.repeat_fd < 0) g.repeat_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
  g.reg = wl_display_get_registry(g.dpy);
  wl_registry_add_listener(g.reg, &reg_l, NULL);
  bool heard = wl_display_roundtrip(g.dpy) >= 0 && wl_display_roundtrip(g.dpy) >= 0;
  if (heard && g.comp && g.subcomp && g.shm && g.layer && g.viewporter && g.seat) return 0;
  lost_display();
  return heard ? 2 : 1;
}

// Before waiting: take in what has come, send what is queued. False: the connection is gone.
static bool read_begin(void) {
  int rc = 0;
  while (rc >= 0 && wl_display_prepare_read(g.dpy)) rc = wl_display_dispatch_pending(g.dpy);
  if (rc >= 0 && wl_display_flush(g.dpy) < 0 && errno != EAGAIN) {
    wl_display_cancel_read(g.dpy);
    rc = -1;
  }
  if (rc < 0) lost_display();
  return rc >= 0;
}
// After waiting; `came`: there is something to read.
static bool read_end(bool came) {
  int rc = 0;
  if (came) rc = wl_display_read_events(g.dpy);
  else wl_display_cancel_read(g.dpy);
  if (rc < 0 || wl_display_dispatch_pending(g.dpy) < 0) {
    lost_display();
    return false;
  }
  return true;
}

int cae_wl_hear(int ms, bool (*done)(void)) {
  uint64_t end = cae_mono_ns() + (uint64_t)ms * 1000000u;
  while (g.dpy && !(done && done())) {
    if (!read_begin()) return -1;
    uint64_t now = cae_mono_ns();
    struct pollfd p = {.fd = wl_display_get_fd(g.dpy), .events = POLLIN};
    int rc = now < end ? poll(&p, 1, (int)((end - now) / 1000000u) + 1) : 0;
    bool late = rc == 0 || (rc < 0 && errno != EINTR);
    if (!read_end(rc > 0)) return -1;
    if (late) return done && done() ? 0 : 1;
  }
  return g.dpy ? 0 : -1;
}
bool cae_wl_no_mods(void) { return !mods_now(XKB_STATE_MODS_DEPRESSED); }
bool cae_wl_left(void) { return !g.entered; }
struct wl_display *cae_wl_display(void) { return g.dpy; }
struct wl_registry *cae_wl_registry(void) { return g.reg; }
struct wl_seat *cae_wl_seat(void) { return g.seat; }
struct xkb_keymap *cae_wl_keymap(uint32_t *layout) {
  if (g.state) *layout = xkb_state_serialize_layout(g.state, XKB_STATE_LAYOUT_EFFECTIVE);
  return g.keymap;
}

// ---- showing

static struct zwlr_layer_surface_v1 *layer_for(struct wl_surface *s, const char *name) {
  struct zwlr_layer_surface_v1 *l =
      zwlr_layer_shell_v1_get_layer_surface(g.layer, s, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, name);
  zwlr_layer_surface_v1_add_listener(l, &ls_l, NULL);
  zwlr_layer_surface_v1_set_exclusive_zone(l, -1);
  return l;
}
// One channel of straight 0xAARRGGBB, premultiplied, in 32 bits.
static uint32_t channel(uint32_t c, int shift) {
  return (uint32_t)((uint64_t)(c >> shift & 255) * (c >> 24) * 0x01010101u / 255);
}
static void make_dim(uint32_t c) {
  g.dim = wl_compositor_create_surface(g.comp);
  g.dim_layer = layer_for(g.dim, "caedes-dim");
  zwlr_layer_surface_v1_set_anchor(g.dim_layer, 15);
  g.dim_view = wp_viewporter_get_viewport(g.viewporter, g.dim);
  g.dim_buf = wp_single_pixel_buffer_manager_v1_create_u32_rgba_buffer(g.pixel, channel(c, 16), channel(c, 8), channel(c, 0),
                                                                       (c >> 24) * 0x01010101u);
  wl_buffer_add_listener(g.dim_buf, &once_l, NULL);
  if (!c) {
    struct wl_region *none = wl_compositor_create_region(g.comp);
    wl_surface_set_input_region(g.dim, none);
    wl_region_destroy(none);
  }
  wl_surface_commit(g.dim);
}
static void make_panel(void) {
  const char *desktop = getenv("XDG_CURRENT_DESKTOP");
  g.sway = getenv("SWAYSOCK") && !(desktop && strstr(desktop, "KDE"));
  g.root = wl_compositor_create_surface(g.comp);
  g.panel = wl_compositor_create_surface(g.comp);
  g.sub = wl_subcompositor_get_subsurface(g.subcomp, g.panel, g.root);
  wl_subsurface_set_position(g.sub, MARGIN, MARGIN);
  wl_subsurface_set_desync(g.sub);
  g.root_layer = layer_for(g.root, "caedes");
  zwlr_layer_surface_v1_set_keyboard_interactivity(g.root_layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND);
  g.root_view = wp_viewporter_get_viewport(g.viewporter, g.root);
  g.panel_view = wp_viewporter_get_viewport(g.viewporter, g.panel);
  if (!g.fractional) return;
  g.root_scale = wp_fractional_scale_manager_v1_get_fractional_scale(g.fractional, g.root);
  wp_fractional_scale_v1_add_listener(g.root_scale, &fs_l, NULL);
}
// Ask for a blurred desktop behind the panel, row by row in its corners so that nothing sticks out of them.
static void set_glass(void) {
  if (!g.effects) return;
  if (!g.blur) g.blur = ext_background_effect_manager_v1_get_background_effect(g.effects, g.root);
  struct wl_region *r = wl_compositor_create_region(g.comp);
  for (int32_t y = 0; g.glass && y < g.glass; y++) {
    float up = (float)(g.glass - y) - 0.5f, k = (float)g.glass;
    int32_t in = (int32_t)ceilf(k - __builtin_elementwise_sqrt(k * k - up * up));
    wl_region_add(r, MARGIN + in, MARGIN + y, g.w - 2 * in, 1);
    wl_region_add(r, MARGIN + in, MARGIN + g.h - 1 - y, g.w - 2 * in, 1);
  }
  if (g.glass) wl_region_add(r, MARGIN, MARGIN + g.glass, g.w, g.h - 2 * g.glass);
  ext_background_effect_surface_v1_set_blur_region(g.blur, r);
  wl_region_destroy(r);
}
static bool placed(void) { return g.closed || (g.configured && (!g.dim_buf || g.dim_configured)); }

// Show an empty panel, or give the one that is up another size. 0 done, 1 no display, 2 no layer-shell,
// 3 the desktop gave it no place. `dim` is straight 0xAARRGGBB laid over the whole screen. It is always there, for it tells how
// large the screen is: 1 is clear and only hears clicks, 0 does not even that.
int32_t cae_wl_show(int32_t w, int32_t h, uint32_t dim, int32_t glass) {
  int32_t rc = cae_wl_connect();
  if (rc) return rc;
  if (g.root && g.w == w && g.h == h && g.glass == glass) return 0;
  g.glass = glass;
  g.w = w;
  g.h = h;
  if (!g.root && g.pixel) make_dim(dim);
  if (!g.root) make_panel();
  g.configured = false;
  zwlr_layer_surface_v1_set_size(g.root_layer, (uint32_t)(w + 2 * MARGIN), (uint32_t)(h + 2 * MARGIN));
  // Clicks on the shadow belong to whatever lies under it.
  struct wl_region *none = wl_compositor_create_region(g.comp);
  wl_surface_set_input_region(g.root, none);
  wl_region_destroy(none);
  wl_surface_commit(g.root);
  int heard = cae_wl_hear(SHOW_MS, placed);
  if (heard < 0) return 1;
  if (heard > 0 || g.closed) {
    cae_wl_hide();
    return 3;
  }
  wp_viewport_set_destination(g.root_view, w + 2 * MARGIN, h + 2 * MARGIN);
  wp_viewport_set_destination(g.panel_view, w, h);
  if (g.dim_buf) {
    wl_surface_attach(g.dim, g.dim_buf, 0, 0);
    wl_surface_damage_buffer(g.dim, 0, 0, 1, 1);
    g.dim_buf = NULL;  // `once_release` destroys it
  }
  draw_shadow();
  set_glass();
  // The dimming and the shadow go up with the first frame of the panel. Sent now, they would take
  // the next screen refresh, and the panel would wait for the one after.
  g.held = true;
  drop_buffers();
  push(PAINT);
  return 0;
}
// CAEDES_GLASS makes the panel see-through where nothing blurs, for pictures only.
int32_t cae_wl_blurs(void) { return g.glass && (g.can_blur || getenv("CAEDES_GLASS")); }
int32_t cae_wl_room(int32_t high) { return high ? g.room_h : g.room_w; }
int32_t cae_wl_shown(void) { return g.root != NULL; }
int32_t cae_wl_scale(void) { return g.scale120; }

// The buffer to draw into, or 0 when the compositor still reads both (a paint event follows).
// `slot` says which of the two it is; `fresh` that it holds no earlier frame.
uint64_t cae_wl_begin(int32_t *w, int32_t *h, uint32_t *slot, uint32_t *fresh) {
  if (!g.root || !g.configured) return 0;
  g.cur = g.slot[0].busy ? 1 : 0;
  struct slot *s = &g.slot[g.cur];
  if (s->busy) {
    g.want_paint = true;
    return 0;
  }
  *fresh = !s->px;
  if (!s->px) {
    g.bw = real(g.w);
    g.bh = real(g.h);
    if (!(s->px = shm_buffer(g.bw, g.bh, &s->buf, &s->len))) return 0;
    wl_buffer_add_listener(s->buf, &buf_l, s);
  }
  *slot = (uint32_t)g.cur;
  *w = g.bw;
  *h = g.bh;
  return (uint64_t)(uintptr_t)s->px;
}

static void pf_out(void *d, struct wp_presentation_feedback *f, struct wl_output *o) { (void)d; (void)f; (void)o; }
static void pf_done(void *d, struct wp_presentation_feedback *f, uint32_t sh, uint32_t sl, uint32_t ns, uint32_t r,
                    uint32_t qh, uint32_t ql, uint32_t fl) {
  (void)r; (void)qh; (void)ql; (void)fl;
  uint64_t at = (((uint64_t)sh << 32) | sl) * 1000000000u + ns;
  fprintf(stderr, "caedes-stat presented_us %lld\n", (long long)(at - (uint64_t)(uintptr_t)d) / 1000);
  wp_presentation_feedback_destroy(f);
}
static void pf_drop(void *d, struct wp_presentation_feedback *f) { (void)d; wp_presentation_feedback_destroy(f); }
static const struct wp_presentation_feedback_listener pf_l = {pf_out, pf_done, pf_drop};

// Show rows `y0..y1` of what was drawn. `since_ns` other than 0 reports when it reached the screen.
void cae_wl_commit(int32_t y0, int32_t y1, uint64_t since_ns) {
  if (!g.slot[g.cur].buf || y1 <= y0) return;
  if (since_ns && g.presentation)
    wp_presentation_feedback_add_listener(wp_presentation_feedback(g.presentation, g.panel), &pf_l,
                                          (void *)(uintptr_t)since_ns);
  wl_surface_attach(g.panel, g.slot[g.cur].buf, 0, 0);
  wl_surface_damage_buffer(g.panel, 0, y0, g.bw, y1 - y0);
  wl_surface_commit(g.panel);
  if (g.held && g.dim) wl_surface_commit(g.dim);
  if (g.held) wl_surface_commit(g.root);
  if (g.held && !g.up_ns) g.up_ns = cae_mono_ns();
  g.held = false;
  g.slot[g.cur].busy = true;
  wl_display_flush(g.dpy);
}

// ---- for the app's loop

// Wait for the compositor, a key repeat or one of `fds`, and queue what came. Sets `ready[i]`.
// `timeout` in ms, -1 for ever. Never wakes on its own.
int32_t cae_wl_wait(const int32_t *fds, size_t n, uint8_t *ready, size_t rn, int32_t timeout) {
  struct pollfd p[18];
  if (n > 16 || n > rn) return -1;
  memset(ready, 0, rn);
  if (g.dpy && !read_begin()) return 0;
  for (size_t i = 0; i < n; i++) p[i] = (struct pollfd){.fd = fds[i], .events = POLLIN};
  p[n] = (struct pollfd){.fd = g.dpy ? wl_display_get_fd(g.dpy) : -1, .events = POLLIN};
  p[n + 1] = (struct pollfd){.fd = g.repeat_fd, .events = POLLIN};
  // Sway 1.9 and older never give the keyboard to a panel that only accepts it.
  // One that had it and lost it is not to take it back from another window.
  bool ask = g.sway && g.up_ns && g.keyboard && !g.entered && !g.had_keys && !g.insisted;
  int64_t left = ask ? 150 - (int64_t)((cae_mono_ns() - g.up_ns) / 1000000u) : 0;
  if (ask && (timeout < 0 || timeout > left)) timeout = left > 0 ? (int)left : 0;
  int rc = poll(p, (nfds_t)n + 2, g.head == g.tail ? timeout : 0);
  if (rc < 0 && errno != EINTR) return -1;
  if (g.dpy && !read_end(rc > 0 && p[n].revents)) return 0;
  if (g.closed) {
    cae_wl_hide();
    push(GONE);
  }
  if (ask && !g.had_keys && g.root_layer && g.up_ns && cae_mono_ns() - g.up_ns >= 150000000u) {
    g.insisted = true;
    zwlr_layer_surface_v1_set_keyboard_interactivity(g.root_layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
    wl_surface_commit(g.root);
  }
  for (size_t i = 0; rc > 0 && i < n; i++) ready[i] = p[i].revents != 0;
  uint64_t times;
  if (rc > 0 && p[n + 1].revents && read(g.repeat_fd, &times, 8) == 8 && g.focused) press(g.repeat_key, true);
  return 0;
}

uint32_t cae_wl_next(struct event *out) {
  if (g.head == g.tail) return 0;
  *out = g.ring[g.tail];
  g.tail = (g.tail + 1) % RING;
  return 1;
}

// A token that lets a program we start take the focus. Returns its length, 0 if there is none.
static void tok_done(void *d, struct xdg_activation_token_v1 *t, const char *token) { (void)t; snprintf(d, 128, "%s", token); }
static const struct xdg_activation_token_v1_listener tok_l = {tok_done};
size_t cae_wl_token(const uint8_t *app, size_t app_len, uint8_t *out, size_t cap) {
  if (!g.dpy || !g.activation || cap < 128) return 0;
  out[0] = 0;
  struct xdg_activation_token_v1 *t = xdg_activation_v1_get_activation_token(g.activation);
  xdg_activation_token_v1_add_listener(t, &tok_l, out);
  char id[128];
  if (cae_text(id, sizeof id, app, app_len)) xdg_activation_token_v1_set_app_id(t, id);
  if (g.seat) xdg_activation_token_v1_set_serial(t, g.serial, g.seat);
  if (g.root) xdg_activation_token_v1_set_surface(t, g.root);
  xdg_activation_token_v1_commit(t);
  int rc = wl_display_roundtrip(g.dpy);
  xdg_activation_token_v1_destroy(t);
  if (rc < 0) lost_display();
  return strnlen((char *)out, cap);
}
