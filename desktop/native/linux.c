// The tray icon of Linux: a StatusNotifierItem with a menu (com.canonical.dbusmenu) and notifications, all over D-Bus.
// libdbus is opened when it is needed: without it the app runs, and has no tray.
#define _GNU_SOURCE
#include "unix.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// --- libdbus, as far as it is used --------------------------------------------------------------------------------------

typedef struct DBusConnection Bus;
typedef struct DBusMessage Msg;
typedef struct { _Alignas(8) char room[160]; } Iter;    // DBusMessageIter is smaller
typedef struct { const char *name, *message; unsigned bits; void *pad; } Fault;

#define CALLS(X) \
    X(int, threads_init_default, (void)) \
    X(Bus *, bus_get_private, (int, Fault *)) \
    X(int, bus_request_name, (Bus *, const char *, unsigned, Fault *)) \
    X(void, bus_add_match, (Bus *, const char *, Fault *)) \
    X(void, connection_set_exit_on_disconnect, (Bus *, unsigned)) \
    X(void, connection_close, (Bus *)) \
    X(void, connection_unref, (Bus *)) \
    X(unsigned, connection_send, (Bus *, Msg *, uint32_t *)) \
    X(void, connection_flush, (Bus *)) \
    X(unsigned, connection_read_write, (Bus *, int)) \
    X(unsigned, connection_get_unix_fd, (Bus *, int *)) \
    X(Msg *, connection_pop_message, (Bus *)) \
    X(Msg *, message_new_method_call, (const char *, const char *, const char *, const char *)) \
    X(Msg *, message_new_method_return, (Msg *)) \
    X(Msg *, message_new_error, (Msg *, const char *, const char *)) \
    X(Msg *, message_new_signal, (const char *, const char *, const char *)) \
    X(void, message_unref, (Msg *)) \
    X(int, message_get_type, (Msg *)) \
    X(const char *, message_get_path, (Msg *)) \
    X(const char *, message_get_interface, (Msg *)) \
    X(const char *, message_get_member, (Msg *)) \
    X(unsigned, message_get_no_reply, (Msg *)) \
    X(uint32_t, message_get_reply_serial, (Msg *)) \
    X(unsigned, message_iter_init, (Msg *, Iter *)) \
    X(void, message_iter_init_append, (Msg *, Iter *)) \
    X(int, message_iter_get_arg_type, (Iter *)) \
    X(void, message_iter_get_basic, (Iter *, void *)) \
    X(unsigned, message_iter_next, (Iter *)) \
    X(void, message_iter_recurse, (Iter *, Iter *)) \
    X(unsigned, message_iter_append_basic, (Iter *, int, const void *)) \
    X(unsigned, message_iter_append_fixed_array, (Iter *, int, const void *, int)) \
    X(unsigned, message_iter_open_container, (Iter *, int, const char *, Iter *)) \
    X(unsigned, message_iter_close_container, (Iter *, Iter *)) \
    X(void, error_init, (Fault *)) \
    X(void, error_free, (Fault *))

#define FIELD(type, name, args) type (*name) args;
static struct { CALLS(FIELD) } d;

static pthread_once_t once = PTHREAD_ONCE_INIT;
static bool loaded;

static void load(void) {
    void *lib = dlopen("libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return;
#define FIND(type, name, args) if (!(d.name = (type (*) args)dlsym(lib, "dbus_" #name))) return;
    CALLS(FIND)
    loaded = d.threads_init_default() != 0;
}

enum { CALL = 1, RETURN = 2, ERROR = 3, SIGNAL = 4 };

static void put(Iter *i, int type, const void *v) { d.message_iter_append_basic(i, type, v); }
static void put_s(Iter *i, const char *s) { put(i, 's', &s); }
static void put_i(Iter *i, int32_t v) { put(i, 'i', &v); }
static void put_u(Iter *i, uint32_t v) { put(i, 'u', &v); }
static void put_b(Iter *i, bool v) { uint32_t b = v; put(i, 'b', &b); }
static void open_in(Iter *i, int type, const char *sig, Iter *in) { d.message_iter_open_container(i, type, sig, in); }
static void close_in(Iter *i, Iter *in) { d.message_iter_close_container(i, in); }

static const char *read_s(Iter *i) {
    const char *s = "";
    int t = d.message_iter_get_arg_type(i);
    if (t == 's' || t == 'o') d.message_iter_get_basic(i, &s);
    return s;
}
static int32_t read_i(Iter *i) {
    int32_t v = 0;
    int t = d.message_iter_get_arg_type(i);
    if (t == 'i' || t == 'u' || t == 'b') d.message_iter_get_basic(i, &v);
    return v;
}

// --- the tray -----------------------------------------------------------------------------------------------------------

#define ITEM "org.kde.StatusNotifierItem"
#define ITEM_PATH "/StatusNotifierItem"
#define WATCHER "org.kde.StatusNotifierWatcher"
#define WATCHER_PATH "/StatusNotifierWatcher"
#define MENU "com.canonical.dbusmenu"
#define MENU_PATH "/MenuBar"
#define PROPS "org.freedesktop.DBus.Properties"
#define NOTE "org.freedesktop.Notifications"
#define NOTE_PATH "/org/freedesktop/Notifications"
#define TOP 0

typedef struct { uint8_t *argb; int32_t w, h; } Picture;

typedef struct {
    pthread_mutex_t mu;         // over `next`, `picture`, `note` and `quit`
    pthread_t thread;
    int poke[2];
    Bus *bus;
    char name[80];
    BukEvents events;
    _Atomic bool there;
    bool runs;                  // without libdbus or a session bus there is no thread, and nobody shows the icon

    BukModel next;
    bool has_next, new_picture, quit;
    Picture picture;
    char *note[3];              // id, title, text
    bool has_note;
    char *pick;                 // for the tests
    _Atomic int picked;

    // Of the thread alone.
    BukModel model;
    int32_t base;               // the number of the first item; higher with other items, so a late click finds none
    uint32_t revision;
    Picture shown;
    uint32_t asked_register, asked_host, asked_note, note_on;
    char *note_id;
} Tray;

static void send(Tray *t, Msg *m, uint32_t *serial) {
    if (!m) return;
    d.connection_send(t->bus, m, serial);
    d.message_unref(m);
}

static void put_pixmaps(Tray *t, Iter *i) {
    Iter list, one, bytes;
    open_in(i, 'a', "(iiay)", &list);
    if (t->shown.argb) {
        open_in(&list, 'r', nullptr, &one);
        put_i(&one, t->shown.w);
        put_i(&one, t->shown.h);
        open_in(&one, 'a', "y", &bytes);
        d.message_iter_append_fixed_array(&bytes, 'y', &t->shown.argb, t->shown.w * t->shown.h * 4);
        close_in(&one, &bytes);
        close_in(&list, &one);
    }
    close_in(i, &list);
}

static const char *title(Tray *t) { return t->model.tip && t->model.tip[0] ? t->model.tip : program_invocation_short_name; }

static const char *const item_props[] = { "Category", "Id", "Title", "Status", "WindowId", "IconName", "IconPixmap",
    "OverlayIconName", "AttentionIconName", "ToolTip", "ItemIsMenu", "Menu" };

// Appends the property as a variant. False when there is none of that name.
static bool put_item_prop(Tray *t, Iter *i, const char *p) {
    Iter v, tip, none;
    const char *s = nullptr;
    if (!strcmp(p, "Category")) s = "ApplicationStatus";
    else if (!strcmp(p, "Id")) s = program_invocation_short_name;
    else if (!strcmp(p, "Title")) s = title(t);
    else if (!strcmp(p, "Status")) s = "Active";
    else if (!strcmp(p, "IconName")) s = t->shown.argb ? "" : "application-x-executable";
    else if (!strcmp(p, "OverlayIconName") || !strcmp(p, "AttentionIconName")) s = "";
    if (s) {
        open_in(i, 'v', "s", &v);
        put_s(&v, s);
    } else if (!strcmp(p, "WindowId")) {
        open_in(i, 'v', "i", &v);
        put_i(&v, 0);
    } else if (!strcmp(p, "ItemIsMenu")) {
        open_in(i, 'v', "b", &v);
        put_b(&v, false);
    } else if (!strcmp(p, "Menu")) {
        const char *path = MENU_PATH;
        open_in(i, 'v', "o", &v);
        put(&v, 'o', &path);
    } else if (!strcmp(p, "IconPixmap")) {
        open_in(i, 'v', "a(iiay)", &v);
        put_pixmaps(t, &v);
    } else if (!strcmp(p, "ToolTip")) {
        open_in(i, 'v', "(sa(iiay)ss)", &v);
        open_in(&v, 'r', nullptr, &tip);
        put_s(&tip, "");
        open_in(&tip, 'a', "(iiay)", &none);
        close_in(&tip, &none);
        put_s(&tip, title(t));
        put_s(&tip, "");
        close_in(&v, &tip);
    } else return false;
    close_in(i, &v);
    return true;
}

static const char *const menu_props[] = { "Version", "TextDirection", "Status" };

static bool put_menu_prop(Tray *t, Iter *i, const char *p) {
    (void)t;
    Iter v;
    if (!strcmp(p, "Version")) {
        open_in(i, 'v', "u", &v);
        put_u(&v, 3);
    } else if (!strcmp(p, "TextDirection") || !strcmp(p, "Status")) {
        open_in(i, 'v', "s", &v);
        put_s(&v, p[0] == 'S' ? "normal" : "ltr");
    } else return false;
    close_in(i, &v);
    return true;
}

static void pair_s(Iter *dict, const char *key, const char *value) {
    Iter e, v;
    open_in(dict, 'e', nullptr, &e);
    put_s(&e, key);
    open_in(&e, 'v', "s", &v);
    put_s(&v, value);
    close_in(&e, &v);
    close_in(dict, &e);
}
static void pair_b(Iter *dict, const char *key, bool value) {
    Iter e, v;
    open_in(dict, 'e', nullptr, &e);
    put_s(&e, key);
    open_in(&e, 'v', "b", &v);
    put_b(&v, value);
    close_in(&e, &v);
    close_in(dict, &e);
}

static void put_look(Tray *t, Iter *i, int32_t at) {
    Iter dict, e, v;
    open_in(i, 'a', "{sv}", &dict);
    if (at < 0) pair_s(&dict, "children-display", "submenu");
    else {
        const BukItem *b = &t->model.items[at];
        if (b->kind == '-') pair_s(&dict, "type", "separator");
        else {
            // An underscore marks a shortcut letter; a text of the model has none.
            size_t n = strlen(b->text);
            char *label = malloc(n * 2 + 1), *to = label;
            for (const char *c = b->text; label && *c; c++) {
                if (*c == '_') *to++ = '_';
                *to++ = *c == '\t' ? ' ' : *c;
            }
            if (label) *to = 0;
            pair_s(&dict, "label", label ? label : "");
            free(label);
            pair_b(&dict, "enabled", b->enabled);
            pair_b(&dict, "visible", true);
            if (b->kind == 's') pair_s(&dict, "children-display", "submenu");
            if (b->kind == 'k') {
                pair_s(&dict, "toggle-type", "checkmark");
                open_in(&dict, 'e', nullptr, &e);
                put_s(&e, "toggle-state");
                open_in(&e, 'v', "i", &v);
                put_i(&v, b->checked);
                close_in(&e, &v);
                close_in(&dict, &e);
            }
        }
    }
    close_in(i, &dict);
}

// The item `at` (-1: the menu itself) with what is below it, `depth` levels deep; -1 is all of it.
static void put_layout(Tray *t, Iter *i, int32_t at, int32_t depth) {
    Iter one, list, v;
    open_in(i, 'r', nullptr, &one);
    put_i(&one, at < 0 ? TOP : t->base + at);
    put_look(t, &one, at);
    open_in(&one, 'a', "v", &list);
    if (depth != 0) for (int32_t k = at + 1; k < t->model.len; k++) {
        const BukItem *b = &t->model.items[k];
        if (b->parent != at || b->kind == 'e') continue;
        open_in(&list, 'v', "(ia{sv}av)", &v);
        put_layout(t, &v, k, depth < 0 ? -1 : depth - 1);
        close_in(&list, &v);
    }
    close_in(&one, &list);
    close_in(i, &one);
}

// The place of the item a host calls `number`: -1 is the menu, -2 none.
static int32_t place(Tray *t, int32_t number) {
    if (number == TOP) return -1;
    int32_t at = number - t->base;
    return at >= 0 && at < t->model.len && t->model.items[at].kind != 'e' ? at : -2;
}

static void hear(Tray *t, int32_t number, const char *what) {
    int32_t at = place(t, number);
    if (at < 0 || strcmp(what, "clicked") != 0) return;
    const BukItem *b = &t->model.items[at];
    if ((b->kind != 'c' && b->kind != 'k') || !b->enabled) return;
    buk_events_push(&t->events, 2, b->id);
    buk_unix_wake();
}

static void put_all(Tray *t, Iter *i, bool menu) {
    Iter dict, e;
    const char *const *names = menu ? menu_props : item_props;
    size_t n = menu ? sizeof menu_props / sizeof *menu_props : sizeof item_props / sizeof *item_props;
    open_in(i, 'a', "{sv}", &dict);
    for (size_t k = 0; k < n; k++) {
        open_in(&dict, 'e', nullptr, &e);
        put_s(&e, names[k]);
        if (menu) put_menu_prop(t, &e, names[k]);
        else put_item_prop(t, &e, names[k]);
        close_in(&dict, &e);
    }
    close_in(i, &dict);
}

static const char *const about =
    "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\" \"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">\n"
    "<node><interface name=\"" ITEM "\">"
    "<property name=\"Category\" type=\"s\" access=\"read\"/><property name=\"Id\" type=\"s\" access=\"read\"/>"
    "<property name=\"Title\" type=\"s\" access=\"read\"/><property name=\"Status\" type=\"s\" access=\"read\"/>"
    "<property name=\"WindowId\" type=\"i\" access=\"read\"/><property name=\"IconName\" type=\"s\" access=\"read\"/>"
    "<property name=\"IconPixmap\" type=\"a(iiay)\" access=\"read\"/><property name=\"OverlayIconName\" type=\"s\" access=\"read\"/>"
    "<property name=\"AttentionIconName\" type=\"s\" access=\"read\"/><property name=\"ToolTip\" type=\"(sa(iiay)ss)\" access=\"read\"/>"
    "<property name=\"ItemIsMenu\" type=\"b\" access=\"read\"/><property name=\"Menu\" type=\"o\" access=\"read\"/>"
    "<method name=\"Activate\"><arg type=\"i\" direction=\"in\"/><arg type=\"i\" direction=\"in\"/></method>"
    "<method name=\"SecondaryActivate\"><arg type=\"i\" direction=\"in\"/><arg type=\"i\" direction=\"in\"/></method>"
    "<method name=\"ContextMenu\"><arg type=\"i\" direction=\"in\"/><arg type=\"i\" direction=\"in\"/></method>"
    "<method name=\"Scroll\"><arg type=\"i\" direction=\"in\"/><arg type=\"s\" direction=\"in\"/></method>"
    "<signal name=\"NewTitle\"/><signal name=\"NewIcon\"/><signal name=\"NewToolTip\"/></interface>"
    "<interface name=\"" MENU "\">"
    "<property name=\"Version\" type=\"u\" access=\"read\"/><property name=\"TextDirection\" type=\"s\" access=\"read\"/>"
    "<property name=\"Status\" type=\"s\" access=\"read\"/>"
    "<method name=\"GetLayout\"><arg type=\"i\" direction=\"in\"/><arg type=\"i\" direction=\"in\"/><arg type=\"as\" direction=\"in\"/>"
    "<arg type=\"u\" direction=\"out\"/><arg type=\"(ia{sv}av)\" direction=\"out\"/></method>"
    "<method name=\"GetGroupProperties\"><arg type=\"ai\" direction=\"in\"/><arg type=\"as\" direction=\"in\"/><arg type=\"a(ia{sv})\" direction=\"out\"/></method>"
    "<method name=\"Event\"><arg type=\"i\" direction=\"in\"/><arg type=\"s\" direction=\"in\"/><arg type=\"v\" direction=\"in\"/><arg type=\"u\" direction=\"in\"/></method>"
    "<method name=\"EventGroup\"><arg type=\"a(isvu)\" direction=\"in\"/><arg type=\"ai\" direction=\"out\"/></method>"
    "<method name=\"AboutToShow\"><arg type=\"i\" direction=\"in\"/><arg type=\"b\" direction=\"out\"/></method>"
    "<method name=\"AboutToShowGroup\"><arg type=\"ai\" direction=\"in\"/><arg type=\"ai\" direction=\"out\"/><arg type=\"ai\" direction=\"out\"/></method>"
    "<signal name=\"LayoutUpdated\"><arg type=\"u\"/><arg type=\"i\"/></signal></interface>"
    "<interface name=\"" PROPS "\"><method name=\"Get\"><arg type=\"s\" direction=\"in\"/><arg type=\"s\" direction=\"in\"/><arg type=\"v\" direction=\"out\"/></method>"
    "<method name=\"GetAll\"><arg type=\"s\" direction=\"in\"/><arg type=\"a{sv}\" direction=\"out\"/></method></interface></node>";

static void answer(Tray *t, Msg *m) {
    const char *path = d.message_get_path(m), *face = d.message_get_interface(m), *member = d.message_get_member(m);
    if (!path) path = "";
    if (!face) face = "";
    if (!member) member = "";
    bool menu = !strcmp(path, MENU_PATH), item = !strcmp(path, ITEM_PATH), known = menu || item;
    Msg *r = d.message_new_method_return(m);
    if (!r) return;
    Iter in, out, list, one, sub;
    bool args = d.message_iter_init(m, &in);
    d.message_iter_init_append(r, &out);
    if (!strcmp(face, "org.freedesktop.DBus.Peer")) known = !strcmp(member, "Ping");
    else if (!strcmp(member, "Introspect")) {
        known = true;
        put_s(&out, about);
    } else if (!known) {
    } else if (!strcmp(face, PROPS)) {
        if (!strcmp(member, "GetAll")) put_all(t, &out, menu);
        else if (!strcmp(member, "Get") && args && d.message_iter_next(&in)) {
            const char *p = read_s(&in);
            known = menu ? put_menu_prop(t, &out, p) : put_item_prop(t, &out, p);
        } else known = false;
    } else if (item) {
        if (!strcmp(member, "Activate") || !strcmp(member, "SecondaryActivate")) {
            buk_events_push(&t->events, 1, "");
            buk_unix_wake();
        } else known = !strcmp(member, "ContextMenu") || !strcmp(member, "Scroll");
    } else if (!strcmp(member, "GetLayout") && args) {
        int32_t at = place(t, read_i(&in));
        int32_t depth = d.message_iter_next(&in) ? read_i(&in) : -1;
        known = at != -2;
        if (known) {
            put_u(&out, t->revision);
            put_layout(t, &out, at, depth);
        }
    } else if (!strcmp(member, "GetGroupProperties") && args) {
        d.message_iter_recurse(&in, &sub);
        bool all = d.message_iter_get_arg_type(&sub) != 'i';
        open_in(&out, 'a', "(ia{sv})", &list);
        for (int32_t k = 0; all ? k < t->model.len : d.message_iter_get_arg_type(&sub) == 'i'; k++) {
            int32_t at = all ? k : place(t, read_i(&sub));
            if (at != -2 && !(at >= 0 && t->model.items[at].kind == 'e')) {
                open_in(&list, 'r', nullptr, &one);
                put_i(&one, at < 0 ? TOP : t->base + at);
                put_look(t, &one, at);
                close_in(&list, &one);
            }
            if (!all) d.message_iter_next(&sub);
        }
        close_in(&out, &list);
    } else if (!strcmp(member, "Event") && args) {
        int32_t number = read_i(&in);
        if (d.message_iter_next(&in)) hear(t, number, read_s(&in));
    } else if (!strcmp(member, "EventGroup") && args) {
        d.message_iter_recurse(&in, &sub);
        while (d.message_iter_get_arg_type(&sub) == 'r') {
            d.message_iter_recurse(&sub, &one);
            int32_t number = read_i(&one);
            if (d.message_iter_next(&one)) hear(t, number, read_s(&one));
            d.message_iter_next(&sub);
        }
        open_in(&out, 'a', "i", &list);
        close_in(&out, &list);
    } else if (!strcmp(member, "AboutToShow")) put_b(&out, false);
    else if (!strcmp(member, "AboutToShowGroup")) {
        for (int k = 0; k < 2; k++) {
            open_in(&out, 'a', "i", &list);
            close_in(&out, &list);
        }
    } else known = false;
    if (!known) {
        d.message_unref(r);
        r = d.message_new_error(m, "org.freedesktop.DBus.Error.UnknownMethod", "not known here");
    }
    if (d.message_get_no_reply(m)) { if (r) d.message_unref(r); }
    else send(t, r, nullptr);
}

static void ask_register(Tray *t) {
    Msg *m = d.message_new_method_call(WATCHER, WATCHER_PATH, WATCHER, "RegisterStatusNotifierItem");
    if (!m) return;
    Iter i;
    d.message_iter_init_append(m, &i);
    put_s(&i, t->name);
    send(t, m, &t->asked_register);
}

static void ask_host(Tray *t) {
    Msg *m = d.message_new_method_call(WATCHER, WATCHER_PATH, PROPS, "Get");
    if (!m) return;
    Iter i;
    d.message_iter_init_append(m, &i);
    put_s(&i, WATCHER);
    put_s(&i, "IsStatusNotifierHostRegistered");
    send(t, m, &t->asked_host);
}

static void set_there(Tray *t, bool there) {
    if (atomic_exchange(&t->there, there) != there) buk_unix_wake();
}

static void item_signal(Tray *t, const char *name) { send(t, d.message_new_signal(ITEM_PATH, ITEM, name), nullptr); }

static void take_message(Tray *t, Msg *m) {
    Iter i, v;
    bool args = d.message_iter_init(m, &i);
    int type = d.message_get_type(m);
    if (type == CALL) { answer(t, m); return; }
    if (type == RETURN || type == ERROR) {
        uint32_t of = d.message_get_reply_serial(m);
        if (of == 0) return;
        if (of == t->asked_register) {
            if (type == RETURN) ask_host(t);
            else set_there(t, false);
        } else if (of == t->asked_host) {
            // A watcher that has no such property still took the item.
            bool host = true;
            if (type == RETURN && args && d.message_iter_get_arg_type(&i) == 'v') {
                d.message_iter_recurse(&i, &v);
                host = read_i(&v) != 0;
            }
            set_there(t, host);
        } else if (of == t->asked_note && type == RETURN && args) t->note_on = (uint32_t)read_i(&i);
        return;
    }
    const char *member = d.message_get_member(m), *face = d.message_get_interface(m);
    if (!member || !face) return;
    if (!strcmp(member, "NameOwnerChanged") && args && !strcmp(read_s(&i), WATCHER)) {
        d.message_iter_next(&i);
        d.message_iter_next(&i);
        if (read_s(&i)[0]) ask_register(t);
        else set_there(t, false);
    } else if (!strcmp(face, WATCHER) && !strncmp(member, "StatusNotifierHost", 18)) ask_host(t);
    else if (!strcmp(face, NOTE) && args && t->note_on && (uint32_t)read_i(&i) == t->note_on) {
        if (!strcmp(member, "ActionInvoked") && d.message_iter_next(&i) && !strcmp(read_s(&i), "default")) {
            buk_events_push(&t->events, 3, t->note_id ? t->note_id : "");
            buk_unix_wake();
        }
        if (!strcmp(member, "NotificationClosed")) t->note_on = 0;
    }
}

// `<`, `>` and `&` are markup in the text of a notification.
static char *plain(const char *s) {
    char *out = malloc(strlen(s) * 5 + 1), *to = out;
    if (!out) return nullptr;
    for (; *s; s++) {
        const char *as = *s == '&' ? "&amp;" : *s == '<' ? "&lt;" : *s == '>' ? "&gt;" : nullptr;
        if (as) to = stpcpy(to, as);
        else *to++ = *s;
    }
    *to = 0;
    return out;
}

static void notify(Tray *t, char *note[3]) {
    Msg *m = d.message_new_method_call(NOTE, NOTE_PATH, NOTE, "Notify");
    char *text = plain(note[2]);
    if (m && text) {
        Iter i, list;
        d.message_iter_init_append(m, &i);
        put_s(&i, program_invocation_short_name);
        put_u(&i, t->note_on);
        put_s(&i, "");
        put_s(&i, note[1]);
        put_s(&i, text);
        open_in(&i, 'a', "s", &list);
        put_s(&list, "default");
        put_s(&list, note[1]);
        close_in(&i, &list);
        open_in(&i, 'a', "{sv}", &list);
        close_in(&i, &list);
        put_i(&i, -1);
        send(t, m, &t->asked_note);
        free(t->note_id);
        t->note_id = note[0];
        note[0] = nullptr;
    } else if (m) d.message_unref(m);
    free(text);
    for (int k = 0; k < 3; k++) free(note[k]);
}

static void take_changes(Tray *t) {
    pthread_mutex_lock(&t->mu);
    BukModel next = t->next;
    bool has_next = t->has_next, new_picture = t->new_picture, has_note = t->has_note;
    Picture picture = t->picture;
    char *note[3] = { t->note[0], t->note[1], t->note[2] };
    char *pick = t->pick;
    t->pick = nullptr;
    t->next = (BukModel){};
    t->picture = (Picture){};
    t->has_next = t->new_picture = t->has_note = false;
    memset(t->note, 0, sizeof t->note);
    pthread_mutex_unlock(&t->mu);
    if (has_next) {
        if (!buk_model_same(&t->model, &next)) t->base += t->model.len;
        bool tip = strcmp(t->model.tip, next.tip) != 0;
        buk_model_drop(&t->model);
        t->model = next;
        t->revision++;
        Msg *m = d.message_new_signal(MENU_PATH, MENU, "LayoutUpdated");
        if (m) {
            Iter i;
            d.message_iter_init_append(m, &i);
            put_u(&i, t->revision);
            put_i(&i, TOP);
            send(t, m, nullptr);
        }
        if (tip) {
            item_signal(t, "NewToolTip");
            item_signal(t, "NewTitle");
        }
    }
    if (new_picture) {
        free(t->shown.argb);
        t->shown = picture;
        item_signal(t, "NewIcon");
    }
    if (has_note) notify(t, note);
    if (pick) {
        int before = 0, after = 0;
        for (int32_t i = 0; i < t->model.len; i++) {
            if (t->model.items[i].id[0] == 0 || strcmp(t->model.items[i].id, pick) != 0) continue;
            pthread_mutex_lock(&t->events.mu);
            before = (int)t->events.len;
            pthread_mutex_unlock(&t->events.mu);
            hear(t, t->base + i, "clicked");
            pthread_mutex_lock(&t->events.mu);
            after = (int)t->events.len;
            pthread_mutex_unlock(&t->events.mu);
        }
        atomic_store(&t->picked, after > before ? 1 : 2);
        free(pick);
    }
}

static void *run(void *arg) {
    Tray *t = arg;
    int fd = -1;
    d.connection_get_unix_fd(t->bus, &fd);
    ask_register(t);
    for (;;) {
        for (Msg *m; (m = d.connection_pop_message(t->bus));) {
            take_message(t, m);
            d.message_unref(m);
        }
        pthread_mutex_lock(&t->mu);
        bool quit = t->quit;
        pthread_mutex_unlock(&t->mu);
        if (quit) break;
        take_changes(t);
        d.connection_flush(t->bus);
        struct pollfd at[2] = { { .fd = t->poke[0], .events = POLLIN }, { .fd = fd, .events = POLLIN } };
        if (poll(at, 2, -1) < 0 && errno != EINTR) break;
        char b[64];
        while (read(t->poke[0], b, sizeof b) > 0) {}
        if (at[1].revents && !d.connection_read_write(t->bus, 0)) {
            // The session bus is gone: nobody shows the icon any more.
            set_there(t, false);
            fd = -1;
        }
    }
    return nullptr;
}

static void poke(Tray *t) { while (write(t->poke[1], "x", 1) < 0 && errno == EINTR) {} }

static Picture picture(const uint8_t *rgba, uint32_t w, uint32_t h) {
    Picture p = {};
    size_t n = (size_t)w * h;
    if (n == 0 || !(p.argb = malloc(n * 4))) return p;
    p.w = (int32_t)w;
    p.h = (int32_t)h;
    for (size_t i = 0; i < n; i++) {
        p.argb[i * 4] = rgba[i * 4 + 3];
        memcpy(&p.argb[i * 4 + 1], &rgba[i * 4], 3);
    }
    return p;
}

static void drop(Tray *t) {
    if (t->bus) {
        d.connection_close(t->bus);
        d.connection_unref(t->bus);
    }
    for (int i = 0; i < 2; i++) if (t->poke[i] >= 0) close(t->poke[i]);
    for (int i = 0; i < 3; i++) free(t->note[i]);
    buk_model_drop(&t->model);
    buk_model_drop(&t->next);
    free(t->picture.argb);
    free(t->shown.argb);
    free(t->note_id);
    free(t->pick);
    buk_events_drop(&t->events);
    pthread_mutex_destroy(&t->mu);
    free(t);
}

// 0 when `model` can't be read.
uint64_t buk_unix_tray_open(const uint8_t *model, uint64_t n, const uint8_t *rgba, uint32_t w, uint32_t h) {
    pthread_once(&once, load);
    Tray *t = calloc(1, sizeof *t);
    if (!t) return 0;
    static _Atomic int count;
    atomic_init(&t->picked, 0);
    t->poke[0] = t->poke[1] = -1;
    t->base = 1;
    pthread_mutex_init(&t->mu, nullptr);
    pthread_mutex_init(&t->events.mu, nullptr);
    if (!buk_model_read(&t->model, model, n) || pipe2(t->poke, O_CLOEXEC | O_NONBLOCK) != 0) { drop(t); return 0; }
    t->shown = picture(rgba, w, h);
    Fault e;
    if (loaded) {
        d.error_init(&e);
        t->bus = d.bus_get_private(0, &e);
    }
    if (t->bus) {
        d.connection_set_exit_on_disconnect(t->bus, 0);
        snprintf(t->name, sizeof t->name, ITEM "-%d-%d", (int)getpid(), atomic_fetch_add(&count, 1) + 1);
        d.bus_request_name(t->bus, t->name, 4, &e);
        d.bus_add_match(t->bus, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='" WATCHER "'", nullptr);
        d.bus_add_match(t->bus, "type='signal',interface='" WATCHER "'", nullptr);
        d.bus_add_match(t->bus, "type='signal',interface='" NOTE "'", nullptr);
        t->runs = pthread_create(&t->thread, nullptr, run, t) == 0;
    }
    if (loaded) d.error_free(&e);
    return (uint64_t)(uintptr_t)t;
}

void buk_unix_tray_set(uint64_t h, const uint8_t *model, uint64_t n) {
    Tray *t = (Tray *)(uintptr_t)h;
    BukModel next;
    if (!buk_model_read(&next, model, n)) return;
    pthread_mutex_lock(&t->mu);
    buk_model_drop(&t->next);
    t->next = next;
    t->has_next = true;
    pthread_mutex_unlock(&t->mu);
    poke(t);
}

void buk_unix_tray_icon(uint64_t h, const uint8_t *rgba, uint32_t w, uint32_t ht) {
    Tray *t = (Tray *)(uintptr_t)h;
    Picture p = picture(rgba, w, ht);
    pthread_mutex_lock(&t->mu);
    free(t->picture.argb);
    t->picture = p;
    t->new_picture = true;
    pthread_mutex_unlock(&t->mu);
    poke(t);
}

void buk_unix_tray_notify(uint64_t h, const uint8_t *what) {
    Tray *t = (Tray *)(uintptr_t)h;
    const char *s = (const char *)what;
    pthread_mutex_lock(&t->mu);
    for (int i = 0; i < 3; i++, s += strlen(s) + 1) {
        free(t->note[i]);
        t->note[i] = strdup(s);
    }
    t->has_note = t->note[0] && t->note[1] && t->note[2];
    pthread_mutex_unlock(&t->mu);
    poke(t);
}

int64_t buk_unix_tray_next(uint64_t h, uint8_t *out, uint64_t cap) { return buk_events_pop(&((Tray *)(uintptr_t)h)->events, out, cap); }

// Whether a panel shows the icon now.
uint32_t buk_unix_tray_there(uint64_t h) { return atomic_load(&((Tray *)(uintptr_t)h)->there); }

void buk_unix_tray_close(uint64_t h) {
    Tray *t = (Tray *)(uintptr_t)h;
    pthread_mutex_lock(&t->mu);
    t->quit = true;
    pthread_mutex_unlock(&t->mu);
    poke(t);
    if (t->runs) pthread_join(t->thread, nullptr);
    drop(t);
}

// --- the window ---------------------------------------------------------------------------------------------------------

// `buk.run` leaves the window here. An app with a loop of its own has none, and looks at its tray when it likes.
extern __attribute__((weak)) _Atomic uint64_t buk_window;
extern __attribute__((weak)) uint64_t blood_ui_post_event(uint64_t host, uint64_t kind, uint64_t mods, int64_t a, int64_t b);

void buk_unix_wake(void) {
    uint64_t host = &buk_window ? atomic_load(&buk_window) : 0;
    // A kind no window knows: it only ends the wait.
    if (host && blood_ui_post_event) blood_ui_post_event(host, 9000, 0, 0, 0);
}

typedef unsigned long Xid;
typedef struct { char *name, *class; } XHint;
typedef struct { int type; unsigned long serial; int send; void *display; Xid window, message; int format; long l[5]; long room[24]; } XNote;

static int x_quiet(void *display, void *event) { (void)display; (void)event; return 0; }

// Finds the first window of `pid`. Without `icon` the window manager is asked to raise it, else it gets this icon: the
// width, the height and the pixels. Under Wayland an app can do neither: this does nothing.
static void window_of(uint32_t pid, const unsigned long *icon, unsigned long size) {
    if (!getenv("DISPLAY")) return;
    void *lib = dlopen("libX11.so.6", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return;
#define X(type, name, args) type (*name) args = (type (*) args)dlsym(lib, #name)
    X(void *, XOpenDisplay, (const char *));
    X(int, XCloseDisplay, (void *));
    X(Xid, XDefaultRootWindow, (void *));
    X(Xid, XInternAtom, (void *, const char *, int));
    X(int, XGetWindowProperty, (void *, Xid, Xid, long, long, int, Xid, Xid *, int *, unsigned long *, unsigned long *, unsigned char **));
    X(int, XChangeProperty, (void *, Xid, Xid, Xid, int, int, const unsigned char *, int));
    X(int, XQueryTree, (void *, Xid, Xid *, Xid *, Xid **, unsigned *));
    X(int, XGetClassHint, (void *, Xid, XHint *));
    X(int, XSendEvent, (void *, Xid, int, long, void *));
    X(int, XFree, (void *));
    X(int, XSync, (void *, int));
    X(void *, XSetErrorHandler, (void *));
#undef X
    void *x = XOpenDisplay && XCloseDisplay && XDefaultRootWindow && XInternAtom && XGetWindowProperty && XGetClassHint &&
        XChangeProperty && XQueryTree && XSendEvent && XFree && XSync && XSetErrorHandler ? XOpenDisplay(nullptr) : nullptr;
    if (x) {
        // A window can go while it is asked.
        void *was = XSetErrorHandler((void *)x_quiet);
        Xid root = XDefaultRootWindow(x), type;
        int format;
        unsigned long n = 0, left;
        unsigned char *list = nullptr;
        XGetWindowProperty(x, root, XInternAtom(x, "_NET_CLIENT_LIST", 0), 0, 4096, 0, 33, &type, &format, &n, &left, &list);
        // A hidden window is in no list, but below the root.
        Xid up, *below = nullptr;
        unsigned more = 0;
        if (icon) XQueryTree(x, root, &up, &up, &below, &more);
        if (!list) n = 0;
        for (unsigned long i = 0; i < n + more; i++) {
            Xid w = i < n ? ((Xid *)(void *)list)[i] : below[i - n];
            unsigned long k = 0;
            unsigned char *owner = nullptr;
            bool ours = false;
            XGetWindowProperty(x, w, XInternAtom(x, "_NET_WM_PID", 0), 0, 1, 0, 6, &type, &format, &k, &left, &owner);
            if (owner && k) ours = *(unsigned long *)(void *)owner == pid;
            else if (pid == (uint32_t)getpid()) {
                // Windows of Blood do not say their process, but the name of their program.
                XHint h = {};
                if (XGetClassHint(x, w, &h)) ours = h.name && !strcmp(h.name, program_invocation_short_name);
                if (h.name) XFree(h.name);
                if (h.class) XFree(h.class);
            }
            if (owner) XFree(owner);
            if (!ours) continue;
            if (icon) {
                XChangeProperty(x, w, XInternAtom(x, "_NET_WM_ICON", 0), 6, 32, 0, (const unsigned char *)icon, (int)size);
                break;
            }
            // 2: as a panel does it for the user.
            XNote e = { .type = 33, .send = 1, .display = x, .window = w, .message = XInternAtom(x, "_NET_ACTIVE_WINDOW", 0), .format = 32, .l = { 2 } };
            XSendEvent(x, root, 0, 0x180000, &e);
            break;
        }
        if (list) XFree(list);
        if (below) XFree(below);
        XSync(x, 0);
        XSetErrorHandler(was);
        XCloseDisplay(x);
    }
    dlclose(lib);
}

void buk_unix_front(uint32_t pid) { window_of(pid, nullptr, 0); }

void buk_unix_icon(const uint8_t *rgba, uint32_t w, uint32_t h) {
    size_t n = (size_t)w * h;
    unsigned long *all = n && n <= 512 * 512 ? malloc((n + 2) * sizeof *all) : nullptr;
    if (!all) return;
    all[0] = w;
    all[1] = h;
    for (size_t i = 0; i < n; i++) {
        const uint8_t *p = rgba + i * 4;
        all[i + 2] = (unsigned long)p[3] << 24 | (unsigned long)p[0] << 16 | (unsigned long)p[1] << 8 | p[2];
    }
    window_of((uint32_t)getpid(), all, n + 2);
    free(all);
}

// Chooses the item with this id as a panel would, for the tests: 1 when it is there and not grey.
uint32_t buk_unix_tray_pick(uint64_t h, const uint8_t *id) {
    Tray *t = (Tray *)(uintptr_t)h;
    if (!t->runs) return 0;
    atomic_store(&t->picked, 0);
    pthread_mutex_lock(&t->mu);
    free(t->pick);
    t->pick = strdup((const char *)id);
    pthread_mutex_unlock(&t->mu);
    poke(t);
    for (int i = 0; i < 2000 && atomic_load(&t->picked) == 0; i++) poll(nullptr, 0, 1);
    return atomic_load(&t->picked) == 1;
}
