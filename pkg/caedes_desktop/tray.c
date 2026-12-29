// The tray icon: a StatusNotifierItem with a com.canonical.dbusmenu menu. Nothing in it ever changes,
// so it only answers questions. sd-bus itself answers those about properties and introspection.
#include "bus.h"
#include <errno.h>
#include <stddef.h>
#include <string.h>

#define WATCHER "org.kde.StatusNotifierWatcher"
// One Caedes runs in each session, so the name needs no process number.
#define NAME "org.kde.StatusNotifierItem-caedes"

// The menu. An entry's place is its id, as in tray.blood; 0 is the menu itself. An empty label is a line.
static const char *const labels[] = { "", "Open", "Settings", "Refresh applications", "Open config file", "", "Quit" };
enum { COUNT = sizeof labels / sizeof *labels };

static sd_bus_slot *slots[3];

// ---- the icon ----
static struct {
    const char *category, *id, *title, *status, *menu, *menu_status, *direction;
    int is_menu;
    unsigned version;
    char **icon_paths;
} facts = { "ApplicationStatus", "caedes", "Caedes", "Active", "/MenuBar", "normal", "ltr", 0, 3, NULL };
static int on_nothing(sd_bus_message *m, void *u, sd_bus_error *e) {
    (void)u, (void)e;
    return sd_bus_reply_method_return(m, NULL);
}
static int on_activate(sd_bus_message *m, void *u, sd_bus_error *e) {
    cae_bus_picked(1);
    return on_nothing(m, u, e);
}
#define FACT(name, type, field) SD_BUS_PROPERTY(name, type, NULL, offsetof(typeof(facts), field), SD_BUS_VTABLE_PROPERTY_CONST)
#define METHOD(name, in, out, f) SD_BUS_METHOD(name, in, out, f, SD_BUS_VTABLE_UNPRIVILEGED)
static const sd_bus_vtable item[] = {
    SD_BUS_VTABLE_START(0),
    FACT("Category", "s", category),
    FACT("Id", "s", id),
    FACT("Title", "s", title),
    FACT("Status", "s", status),
    FACT("IconName", "s", id),
    FACT("ItemIsMenu", "b", is_menu),
    FACT("Menu", "o", menu),
    METHOD("Activate", "ii", "", on_activate),
    // The tray draws the menu itself; the wheel and the middle button do nothing.
    METHOD("SecondaryActivate", "ii", "", on_nothing),
    METHOD("ContextMenu", "ii", "", on_nothing),
    METHOD("Scroll", "is", "", on_nothing),
    METHOD("ProvideXdgActivationToken", "s", "", on_nothing),
    SD_BUS_VTABLE_END,
};

// ---- the menu ----
// Each entry has just one property, sent whatever names were asked for.
static const char *key(int id) { return !id ? "children-display" : *labels[id] ? "label" : "type"; }
static const char *value(int id) { return !id ? "submenu" : *labels[id] ? labels[id] : "separator"; }

static int refuse(sd_bus_error *e) { return sd_bus_error_set(e, SD_BUS_ERROR_INVALID_ARGS, "No such menu entry"); }

// Sends `r`, unless building it failed.
static int finish(int code, sd_bus_message *r) {
    if (code >= 0) code = sd_bus_send(NULL, r, NULL);
    sd_bus_message_unref(r);
    return code;
}
static int on_layout(sd_bus_message *m, void *u, sd_bus_error *e) {
    (void)u;
    sd_bus_message *r = NULL;
    int parent, depth;
    int code = sd_bus_message_read(m, "ii", &parent, &depth);
    if (code < 0) return code;
    if (parent < 0 || parent >= COUNT) return refuse(e);
    code = sd_bus_message_new_method_return(m, &r);
    if (code >= 0) code = sd_bus_message_append(r, "u", 1); // the revision
    if (code >= 0) code = sd_bus_message_open_container(r, 'r', "ia{sv}av");
    if (code >= 0) code = sd_bus_message_append(r, "ia{sv}", parent, 1, key(parent), "s", value(parent));
    if (code >= 0) code = sd_bus_message_open_container(r, 'a', "v");
    for (int i = 1; code >= 0 && !parent && depth && i < COUNT; i++)
        code = sd_bus_message_append(r, "v", "(ia{sv}av)", i, 1, key(i), "s", value(i), 0);
    if (code >= 0) code = sd_bus_message_close_container(r);
    if (code >= 0) code = sd_bus_message_close_container(r);
    return finish(code, r);
}
static int on_group(sd_bus_message *m, void *u, sd_bus_error *e) {
    (void)u, (void)e;
    sd_bus_message *r = NULL;
    const int *ids;
    size_t size;
    int code = sd_bus_message_read_array(m, 'i', (const void **)&ids, &size);
    if (code < 0) return code;
    code = sd_bus_message_new_method_return(m, &r);
    if (code >= 0) code = sd_bus_message_open_container(r, 'a', "(ia{sv})");
    // Each entry once, however often it was asked for. No ids means all of them.
    for (int i = 0; code >= 0 && i < COUNT; i++) {
        int wanted = !size;
        for (size_t k = 0; k < size / sizeof *ids; k++) wanted |= ids[k] == i;
        if (wanted) code = sd_bus_message_append(r, "(ia{sv})", i, 1, key(i), "s", value(i));
    }
    if (code >= 0) code = sd_bus_message_close_container(r);
    return finish(code, r);
}
// The start of `isvu`: an entry and what happened to it.
static int read_event(sd_bus_message *m) {
    int id;
    const char *what;
    int code = sd_bus_message_read(m, "is", &id, &what);
    if (code < 0) return code;
    if (id < 0 || id >= COUNT) return -ENOENT;
    if (*labels[id] && !strcmp(what, "clicked")) cae_bus_picked(id);
    return sd_bus_message_skip(m, "vu");
}
static int on_event(sd_bus_message *m, void *u, sd_bus_error *e) {
    (void)u;
    int code = read_event(m);
    if (code == -ENOENT) return refuse(e);
    return code < 0 ? code : sd_bus_reply_method_return(m, NULL);
}
static int on_events(sd_bus_message *m, void *u, sd_bus_error *e) {
    (void)u;
    int code = sd_bus_message_enter_container(m, 'a', "(isvu)");
    while (code >= 0 && (code = sd_bus_message_enter_container(m, 'r', "isvu")) > 0) {
        code = read_event(m);
        if (code == -ENOENT) return refuse(e);
        if (code >= 0) code = sd_bus_message_exit_container(m);
    }
    return code < 0 ? code : sd_bus_reply_method_return(m, "ai", 0);
}
static int on_show(sd_bus_message *m, void *u, sd_bus_error *e) {
    (void)u, (void)e;
    return sd_bus_reply_method_return(m, "b", 0);
}
static int on_show_group(sd_bus_message *m, void *u, sd_bus_error *e) {
    (void)u, (void)e;
    return sd_bus_reply_method_return(m, "aiai", 0, 0);
}
static const sd_bus_vtable menu[] = {
    SD_BUS_VTABLE_START(0),
    FACT("Version", "u", version),
    FACT("TextDirection", "s", direction),
    FACT("Status", "s", menu_status),
    FACT("IconThemePath", "as", icon_paths),
    METHOD("GetLayout", "iias", "u(ia{sv}av)", on_layout),
    METHOD("GetGroupProperties", "aias", "a(ia{sv})", on_group),
    METHOD("Event", "isvu", "", on_event),
    METHOD("EventGroup", "a(isvu)", "ai", on_events),
    METHOD("AboutToShow", "i", "b", on_show),
    METHOD("AboutToShowGroup", "ai", "aiai", on_show_group),
    SD_BUS_VTABLE_END,
};

// ---- showing it ----
static int announce(void) {
    return sd_bus_call_method_async(cae_bus_session(), NULL, WATCHER, "/StatusNotifierWatcher", WATCHER, "RegisterStatusNotifierItem", NULL, NULL, "s", NAME);
}
// A tray came or went. One that is gone again tells us when it returns.
static int on_tray(sd_bus_message *m, void *u, sd_bus_error *e) {
    (void)u, (void)e;
    const char *name, *old, *now;
    if (!sd_bus_message_get_destination(m) && sd_bus_message_read(m, "sss", &name, &old, &now) >= 0 && *now) announce();
    return 0;
}
static void clear(void) {
    for (int i = 0; i < 3; i++) slots[i] = sd_bus_slot_unref(slots[i]);
}
// Gives up the name, which is what a tray goes by.
void cae_tray_hide(void) {
    clear();
    if (cae_bus_session()) sd_bus_release_name(cae_bus_session(), NAME);
}
// Now, or as soon as there is a tray. 0 or a negative errno: -EEXIST if another copy has the name.
int cae_tray_show(void) {
    static const char rule[] = "type='signal',sender='org.freedesktop.DBus',path='/org/freedesktop/DBus',"
                               "interface='org.freedesktop.DBus',member='NameOwnerChanged',arg0='" WATCHER "'";
    sd_bus *b = cae_bus_session();
    if (!b) return -ENOTCONN;
    clear();
    int code = sd_bus_add_object_vtable(b, &slots[0], "/StatusNotifierItem", "org.kde.StatusNotifierItem", item, &facts);
    if (code >= 0) code = sd_bus_add_object_vtable(b, &slots[1], "/MenuBar", "com.canonical.dbusmenu", menu, &facts);
    if (code >= 0) code = sd_bus_add_match(b, &slots[2], rule, on_tray, NULL);
    if (code >= 0) code = sd_bus_request_name(b, NAME, 0);
    // The name may be ours from an earlier start.
    if (code >= 0 || code == -EALREADY) code = announce();
    return code < 0 ? code : 0;
}
