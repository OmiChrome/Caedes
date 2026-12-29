// Presses the paste keys in the window that has the focus once the panel is gone (KWin's fake input).
#include <linux/input-event-codes.h>
#include <string.h>
#include "shell.h"
#include "protocols/fake-input.h"

enum { LEAVE_MS = 500, SETTLE_MS = 30, RELEASE_MS = 1500 };
static uint32_t name, version;

void cae_paste_seen(uint32_t n, const char *iface, uint32_t v) {
  if (strcmp(iface, org_kde_kwin_fake_input_interface.name)) return;
  name = n;
  version = v;
}
void cae_paste_lost(void) { name = version = 0; }

// The position of the key that types `v` in the current layout, else in any other, else where it is on QWERTY.
static uint32_t v_key(void) {
  uint32_t now = 0;
  struct xkb_keymap *map = cae_wl_keymap(&now);
  for (int pass = 0; map && pass < 2; pass++)
    for (xkb_layout_index_t l = 0; l < xkb_keymap_num_layouts(map); l++)
      for (xkb_keycode_t k = 9; (pass || l == now) && k <= xkb_keymap_max_keycode(map); k++) {
        const xkb_keysym_t *s;
        if (xkb_keymap_key_get_syms_by_level(map, k, l, 0, &s) == 1 && s[0] == XKB_KEY_v) return k - 8;
      }
  return KEY_V;
}

int32_t cae_paste_can(void) { return !cae_wl_connect() && name && version >= 5; }

// Called while the panel is still up. 0 ready, 1 the desktop has no fake input, 2 a modifier key stays
// down: with a held Shift our Ctrl+V would arrive as Ctrl+Shift+V.
int32_t cae_paste_ready(void) {
  if (!cae_paste_can()) return 1;
  return cae_wl_hear(RELEASE_MS, cae_wl_no_mods) ? 2 : 0;
}

// Called right after hiding. 0 sent, 1 no fake input, 3 the focus never left us.
int32_t cae_paste_keys(int32_t shift) {
  if (!name) return 1;
  if (cae_wl_hear(LEAVE_MS, cae_wl_left)) return 3;
  // Having lost the focus does not mean that the next program is ready for keys.
  cae_wl_hear(SETTLE_MS, NULL);
  if (!name) return 1;  // the connection ended meanwhile
  struct org_kde_kwin_fake_input *f = wl_registry_bind(cae_wl_registry(), name, &org_kde_kwin_fake_input_interface, 5);
  org_kde_kwin_fake_input_authenticate(f, "Caedes", "Paste into the window you came from");
  uint32_t chord[] = {KEY_LEFTCTRL, shift ? KEY_LEFTSHIFT : 0, v_key()};
  for (int i = 0; i < 3; i++)
    if (chord[i]) org_kde_kwin_fake_input_keyboard_key(f, chord[i], WL_KEYBOARD_KEY_STATE_PRESSED);
  for (int i = 2; i >= 0; i--)
    if (chord[i]) org_kde_kwin_fake_input_keyboard_key(f, chord[i], WL_KEYBOARD_KEY_STATE_RELEASED);
  org_kde_kwin_fake_input_destroy(f);
  wl_display_flush(cae_wl_display());
  return 0;
}
