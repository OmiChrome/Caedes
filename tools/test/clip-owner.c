// Puts something on the clipboard as a program with a fault, or a large one, would.
//   clip-owner hint      a password manager's copy, its mark behind 9 KB of other formats; says so if anybody reads it
//   clip-owner many      the same formats, and behind them a text; as a design program does
//   clip-owner silent    never answers
//   clip-owner drip      writes a byte every 300 ms, for ever
//   clip-owner png MB    so many megabytes that start as a picture does
// Prints `set` when the clipboard is set, and ends when another program copies.
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-client.h>
#include "ext-data-control-v1.h"

static struct wl_seat *seat;
static struct ext_data_control_manager_v1 *manager;
static const char *kind;
static size_t size;

static void give(int fd, const char *s, size_t n) {
  while (n) {
    ssize_t w = write(fd, s, n);
    if (w <= 0) break;
    s += w;
    n -= (size_t)w;
  }
  close(fd);
}
static void on_send(void *d, struct ext_data_control_source_v1 *s, const char *mime, int32_t fd) {
  (void)d; (void)s; (void)mime;
  if (!strcmp(kind, "many")) give(fd, "text behind them", 16);
  if (!strcmp(kind, "hint")) { puts("READ"); give(fd, "made-up-secret", 14); }
  if (!strcmp(kind, "drip")) {
    if (!fork()) for (;;) if (write(fd, "x", 1) != 1 || usleep(300000)) _exit(0);
    close(fd);
  }
  if (!strcmp(kind, "png")) {
    char *data = calloc(1, size);
    memcpy(data, "\x89PNG\r\n\x1a\n", 8);
    give(fd, data, size);
    free(data);
  }
}
static void on_cancel(void *d, struct ext_data_control_source_v1 *s) { (void)d; (void)s; exit(0); }
static const struct ext_data_control_source_v1_listener source_l = {on_send, on_cancel};

static void on_global(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v) {
  (void)d; (void)v;
  if (!strcmp(i, "wl_seat")) seat = wl_registry_bind(r, n, &wl_seat_interface, 1);
  if (!strcmp(i, "ext_data_control_manager_v1")) manager = wl_registry_bind(r, n, &ext_data_control_manager_v1_interface, 1);
}
static void on_gone(void *d, struct wl_registry *r, uint32_t n) { (void)d; (void)r; (void)n; }
static const struct wl_registry_listener registry_l = {on_global, on_gone};

int main(int c, char **v) {
  if (c < 2) return 2;
  signal(SIGPIPE, SIG_IGN);
  signal(SIGCHLD, SIG_IGN);
  setvbuf(stdout, NULL, _IOLBF, 0);
  kind = v[1];
  size = c > 2 ? (size_t)atol(v[2]) << 20 : 0;
  struct wl_display *d = wl_display_connect(NULL);
  if (!d) return 1;
  wl_registry_add_listener(wl_display_get_registry(d), &registry_l, NULL);
  wl_display_roundtrip(d);
  if (!seat || !manager) return 1;
  struct ext_data_control_source_v1 *s = ext_data_control_manager_v1_create_data_source(manager);
  ext_data_control_source_v1_add_listener(s, &source_l, NULL);
  char name[128];
  if (!strcmp(kind, "many") || !strcmp(kind, "hint"))
    for (int i = 0; i < 90; i++) {
      snprintf(name, sizeof name, "application/x-made-up-%078d", i);
      ext_data_control_source_v1_offer(s, name);
    }
  ext_data_control_source_v1_offer(s, strcmp(kind, "png") ? "text/plain;charset=utf-8" : "image/png");
  if (!strcmp(kind, "hint")) ext_data_control_source_v1_offer(s, "x-kde-passwordManagerHint");
  ext_data_control_device_v1_set_selection(ext_data_control_manager_v1_get_data_device(manager, seat), s);
  wl_display_roundtrip(d);
  puts("set");
  while (wl_display_dispatch(d) >= 0) {}
  return 0;
}
