// What the system wants of a window where Blood has no call for it: 1 light, 16 no animation.
#define _GNU_SOURCE
#include <stdatomic.h>
#include <stdint.h>

// The window whose loop runs, for `buk.desktop`: what it hears from the system on a thread of its own has to wake that
// loop, and on Linux Blood wakes only a window it is told.
_Atomic uint64_t buk_window;
void buk_window_is(uint64_t host) { atomic_store(&buk_window, host); }

#ifndef __linux__
void buk_frame_of_system(void) {}
#endif

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
uint32_t buk_looks(void) {
    uint32_t looks = 1;
    CFPreferencesAppSynchronize(kCFPreferencesAnyApplication);
    CFPropertyListRef style = CFPreferencesCopyAppValue(CFSTR("AppleInterfaceStyle"), kCFPreferencesAnyApplication);
    if (style) {
        if (CFGetTypeID(style) == CFStringGetTypeID() && CFStringCompare(style, CFSTR("Dark"), kCFCompareCaseInsensitive) == kCFCompareEqualTo) looks = 0;
        CFRelease(style);
    }
    CFPreferencesAppSynchronize(CFSTR("com.apple.universalaccess"));
    if (CFPreferencesGetAppBooleanValue(CFSTR("reduceMotion"), CFSTR("com.apple.universalaccess"), nullptr)) looks |= 16;
    return looks;
}
#elif defined __linux__
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wayland-client.h>

static void seen(void *found, struct wl_registry *all, uint32_t name, const char *kind, uint32_t version) {
    (void)all; (void)name; (void)version;
    if (!strcmp(kind, "zxdg_decoration_manager_v1")) *(bool *)found = true;
}
static void gone(void *found, struct wl_registry *all, uint32_t name) { (void)found; (void)all; (void)name; }

// GNOME gives the windows of Wayland no frame, and Blood draws none: they would have no button to close them and could not
// be moved. Such a desktop gives one to the windows of X11, so the window becomes one of those. Before any thread starts.
void buk_frame_of_system(void) {
    const char *x = getenv("DISPLAY"), *wl = getenv("WAYLAND_DISPLAY");
    if (!x || !x[0] || !wl || !wl[0] || getenv("WAYLAND_SOCKET")) return;
    struct wl_display *screen = wl_display_connect(nullptr);
    if (!screen) return;
    bool found = false;
    struct wl_registry *all = wl_display_get_registry(screen);
    static const struct wl_registry_listener listener = { seen, gone };
    wl_registry_add_listener(all, &listener, &found);
    bool heard = wl_display_roundtrip(screen) >= 0;
    wl_registry_destroy(all);
    wl_display_disconnect(screen);
    if (heard && !found) unsetenv("WAYLAND_DISPLAY");
}

// Asked of the desktop portal, over D-Bus. A thread of its own asks and hears of changes, so no frame waits for the bus.
// Without libdbus, a session bus or a portal the window is dark and moves.
typedef struct { _Alignas(8) char room[160]; } Iter;    // DBusMessageIter is smaller

extern __attribute__((weak)) uint64_t blood_ui_post_event(uint64_t host, uint64_t kind, uint64_t mods, int64_t a, int64_t b);

static _Atomic uint32_t known;      // the looks, and 256 once they are known
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t first = PTHREAD_COND_INITIALIZER;
static bool asked;

static void set_known(uint32_t looks) {
    if (atomic_exchange(&known, looks | 256) == (looks | 256)) return;
    uint64_t host = atomic_load(&buk_window);
    // A kind no window knows: it only ends the wait of the loop.
    if (host && blood_ui_post_event) blood_ui_post_event(host, 9000, 0, 0, 0);
}

static void answered(void) {
    pthread_mutex_lock(&mu);
    asked = true;
    pthread_cond_broadcast(&first);
    pthread_mutex_unlock(&mu);
}

static struct {
    void *(*bus_get_private)(int, void *);
    void (*connection_set_exit_on_disconnect)(void *, unsigned);
    void (*bus_add_match)(void *, const char *, void *);
    unsigned (*connection_read_write)(void *, int);
    void *(*connection_pop_message)(void *);
    void *(*connection_send_with_reply_and_block)(void *, void *, int, void *);
    void *(*message_new_method_call)(const char *, const char *, const char *, const char *);
    unsigned (*message_is_signal)(void *, const char *, const char *);
    void (*message_unref)(void *);
    unsigned (*message_iter_init)(void *, Iter *);
    void (*message_iter_init_append)(void *, Iter *);
    unsigned (*message_iter_append_basic)(Iter *, int, const void *);
    int (*message_iter_get_arg_type)(Iter *);
    void (*message_iter_get_basic)(Iter *, void *);
    void (*message_iter_recurse)(Iter *, Iter *);
} d;

#define SETTINGS "org.freedesktop.portal.Settings"

// A number or a yes of the settings; -1 when the portal has none of that name.
static int64_t setting(void *bus, const char *space, const char *key) {
    void *m = d.message_new_method_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", SETTINGS, "Read");
    if (!m) return -1;
    Iter i, v;
    d.message_iter_init_append(m, &i);
    d.message_iter_append_basic(&i, 's', &space);
    d.message_iter_append_basic(&i, 's', &key);
    void *r = d.connection_send_with_reply_and_block(bus, m, 3000, nullptr);
    d.message_unref(m);
    if (!r) return -1;
    int64_t got = -1;
    if (d.message_iter_init(r, &i)) {
        // The value is a variant in a variant.
        while (d.message_iter_get_arg_type(&i) == 'v') {
            d.message_iter_recurse(&i, &v);
            i = v;
        }
        int type = d.message_iter_get_arg_type(&i);
        uint32_t x = 0;
        if (type == 'u' || type == 'b' || type == 'i') {
            d.message_iter_get_basic(&i, &x);
            got = x;
        }
    }
    d.message_unref(r);
    return got;
}

static void ask(void *bus) {
    int64_t dark = setting(bus, "org.freedesktop.appearance", "color-scheme");
    int64_t still = setting(bus, "org.freedesktop.appearance", "reduced-motion");
    if (still < 0) still = setting(bus, "org.gnome.desktop.interface", "enable-animations") == 0;
    if (dark < 0 && still <= 0) return;
    // 0 is a desktop that says nothing, and those are light.
    set_known((dark == 0 || dark == 2 ? 1 : 0) | (still == 1 ? 16 : 0));
}

static void *listen_run(void *arg) {
    (void)arg;
    void *lib = dlopen("libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL);
    void *bus = nullptr;
    if (lib) {
        unsigned (*threads)(void) = (unsigned (*)(void))dlsym(lib, "dbus_threads_init_default");
#define FIND(name) *(void **)&d.name = dlsym(lib, "dbus_" #name)
        FIND(bus_get_private); FIND(connection_set_exit_on_disconnect); FIND(bus_add_match); FIND(connection_read_write);
        FIND(connection_pop_message); FIND(connection_send_with_reply_and_block); FIND(message_new_method_call);
        FIND(message_is_signal); FIND(message_unref); FIND(message_iter_init); FIND(message_iter_init_append);
        FIND(message_iter_append_basic); FIND(message_iter_get_arg_type); FIND(message_iter_get_basic); FIND(message_iter_recurse);
        // libdbus is older than all of these.
        if (threads && d.message_iter_recurse && threads()) bus = d.bus_get_private(0, nullptr);
    }
    if (bus) {
        d.connection_set_exit_on_disconnect(bus, 0);
        d.bus_add_match(bus, "type='signal',interface='" SETTINGS "',member='SettingChanged'", nullptr);
        ask(bus);
    }
    answered();
    // What came while it asked is there already, so look before the wait.
    for (bool changed; bus; ) {
        changed = false;
        for (void *m; (m = d.connection_pop_message(bus));) {
            changed |= d.message_is_signal(m, SETTINGS, "SettingChanged") != 0;
            d.message_unref(m);
        }
        if (changed) ask(bus);
        else if (!d.connection_read_write(bus, -1)) break;
    }
    return nullptr;
}

static void listen_start(void) {
    pthread_t t;
    if (pthread_create(&t, nullptr, listen_run, nullptr) != 0) { asked = true; return; }
    pthread_detach(t);
    // So that the first frame has the right colours; a slow portal only gets it wrong for a moment.
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_nsec += 400000000;
    if (until.tv_nsec >= 1000000000) { until.tv_nsec -= 1000000000; until.tv_sec++; }
    pthread_mutex_lock(&mu);
    while (!asked && pthread_cond_timedwait(&first, &mu, &until) != ETIMEDOUT) {}
    pthread_mutex_unlock(&mu);
}

uint32_t buk_looks(void) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, listen_start);
    return atomic_load(&known) & 255;
}
#else
uint32_t buk_looks(void) { return 0; }
#endif
