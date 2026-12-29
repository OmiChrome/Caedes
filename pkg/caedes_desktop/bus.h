// What tray.c needs of bus.c.
#include <systemd/sd-bus.h>

// The session bus, or NULL.
sd_bus *cae_bus_session(void);
// Blood hears of it as a message of the kind `Picked`.
void cae_bus_picked(int entry);
