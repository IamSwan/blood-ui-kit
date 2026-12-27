// One instance and start with the session on macOS and Linux, and what the two trays share.
#define _GNU_SOURCE
#define _DARWIN_C_SOURCE
#include "unix.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

static void rest(long ms) { nanosleep(&(struct timespec){ ms / 1000, (ms % 1000) * 1000000 }, nullptr); }

// The path of the running program; its length, or 0.
uint64_t buk_unix_exe(uint8_t *out, uint64_t cap) {
    char path[PATH_MAX] = "";
#ifdef __APPLE__
    char raw[PATH_MAX];
    uint32_t size = sizeof raw;
    if (_NSGetExecutablePath(raw, &size) != 0 || !realpath(raw, path)) return 0;
#else
    // An AppImage runs from a mount that is gone after it; its file is what can be started again.
    const char *image = getenv("APPIMAGE");
    if (image && image[0] == '/' && strlen(image) < sizeof path) strcpy(path, image);
    else {
        ssize_t n = readlink("/proc/self/exe", path, sizeof path - 1);
        if (n <= 0) return 0;
        path[n] = 0;
    }
#endif
    size_t n = strlen(path);
    if (n > cap) return 0;
    memcpy(out, path, n);
    return n;
}

uint32_t buk_unix_process(void) { return (uint32_t)getpid(); }

// --- one instance -------------------------------------------------------------------------------------------------------

typedef struct {
    int lock, sock, stop[2];
    bool listens;
    pthread_t ear;
    _Atomic bool told;
    struct sockaddr_un at;
} Lock;

// Where the lock and the signal of `id` are: a folder of this user that the system empties. False: the name is too long.
static bool lock_path(char *out, size_t cap, const char *id, const char *end) {
    char dir[PATH_MAX] = "", small[40];
    // The name of a socket has 103 bytes at most, and the folder of macOS takes half of them. An id can be a path.
    if (strlen(id) > 28 || strchr(id, '/')) {
        uint64_t sum = 14695981039346656037u;
        for (const char *c = id; *c; c++) sum = (sum ^ (uint8_t)*c) * 1099511628211u;
        snprintf(small, sizeof small, "%.11s-%016llx", id, (unsigned long long)sum);
        for (char *c = small; *c; c++) if (*c == '/') *c = '_';
        id = small;
    }
#ifdef __APPLE__
    if (confstr(_CS_DARWIN_USER_TEMP_DIR, dir, sizeof dir) == 0) strcpy(dir, "/tmp");
#else
    const char *run = getenv("XDG_RUNTIME_DIR");
    snprintf(dir, sizeof dir, "%s", run && run[0] == '/' ? run : "/tmp");
#endif
    size_t n = strlen(dir);
    while (n > 1 && dir[n - 1] == '/') dir[--n] = 0;
    int put = snprintf(out, cap, "%s/buk-%u-%s%s", dir, (unsigned)getuid(), id, end);
    return put > 0 && (size_t)put < cap;
}

static void lock_drop(Lock *l) {
    if (l->sock >= 0) {
        unlink(l->at.sun_path);
        close(l->sock);
    }
    if (l->lock >= 0) close(l->lock);
    free(l);
}

// Takes the lock of `id`. 0 with `code` 0: another process has it, and with `signal` it was told. 0 with a code: an error.
uint64_t buk_unix_lock(const uint8_t *id, uint64_t n, uint32_t signal, int32_t *code) {
    *code = 0;
    char name[256], path[PATH_MAX];
    struct sockaddr_un at = { .sun_family = AF_UNIX };
    if (n >= sizeof name) { *code = ENAMETOOLONG; return 0; }
    memcpy(name, id, n);
    name[n] = 0;
    if (!lock_path(path, sizeof path, name, ".lock") || !lock_path(at.sun_path, sizeof at.sun_path, name, ".sock")) {
        *code = ENAMETOOLONG;
        return 0;
    }
    int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    struct stat st;
    if (fd < 0) { *code = errno; return 0; }
    // In a folder all users share, a file of somebody else is no lock of ours.
    if (fstat(fd, &st) != 0 || st.st_uid != getuid()) { close(fd); *code = EACCES; return 0; }
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        int why = errno;
        close(fd);
        if (why != EWOULDBLOCK) { *code = why; return 0; }
        int s = signal ? socket(AF_UNIX, SOCK_DGRAM, 0) : -1;
        if (s >= 0) {
            // The first one may have the lock and not its ear yet.
            for (int i = 0; i < 50; i++) {
                if (sendto(s, "1", 1, 0, (struct sockaddr *)&at, sizeof at) == 1 || errno == ENOBUFS || errno == EAGAIN) break;
                rest(20);
            }
            close(s);
        }
        return 0;
    }
    Lock *l = calloc(1, sizeof *l);
    if (!l) { close(fd); *code = ENOMEM; return 0; }
    l->lock = fd;
    l->sock = l->stop[0] = l->stop[1] = -1;
    l->at = at;
    if (signal) {
        // One left by an instance that crashed: the lock says that nobody hears it.
        unlink(at.sun_path);
        l->sock = socket(AF_UNIX, SOCK_DGRAM, 0);
        if (l->sock < 0 || bind(l->sock, (struct sockaddr *)&at, sizeof at) != 0) {
            *code = errno;
            lock_drop(l);
            return 0;
        }
        fcntl(l->sock, F_SETFD, FD_CLOEXEC);
        fcntl(l->sock, F_SETFL, O_NONBLOCK);
        chmod(at.sun_path, 0600);
    }
    return (uint64_t)(uintptr_t)l;
}

static bool heard(int sock) {
    char b[8];
    bool any = false;
    while (recv(sock, b, sizeof b, 0) > 0) any = true;
    return any;
}

static void *ear_run(void *arg) {
    Lock *l = arg;
    struct pollfd at[2] = { { .fd = l->stop[0], .events = POLLIN }, { .fd = l->sock, .events = POLLIN } };
    for (;;) {
        int n = poll(at, 2, -1);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 || at[0].revents || (at[1].revents & (POLLERR | POLLNVAL))) return nullptr;
        if (heard(l->sock)) {
            atomic_store(&l->told, true);
            buk_unix_wake();
        }
    }
}

// Wakes the window at each launch from now on. 0, or the number of the error.
int32_t buk_unix_lock_listen(uint64_t h) {
    Lock *l = (Lock *)(uintptr_t)h;
    if (l->sock < 0 || l->listens) return 0;
    if (pipe(l->stop) != 0) return errno;
    fcntl(l->stop[0], F_SETFD, FD_CLOEXEC);
    fcntl(l->stop[1], F_SETFD, FD_CLOEXEC);
    int e = pthread_create(&l->ear, nullptr, ear_run, l);
    if (e) { close(l->stop[0]); close(l->stop[1]); return e; }
    l->listens = true;
    return 0;
}

uint32_t buk_unix_lock_told(uint64_t h) {
    Lock *l = (Lock *)(uintptr_t)h;
    if (atomic_exchange(&l->told, false)) return 1;
    return !l->listens && l->sock >= 0 && heard(l->sock);
}

void buk_unix_lock_close(uint64_t h) {
    Lock *l = (Lock *)(uintptr_t)h;
    if (l->listens) {
        while (write(l->stop[1], "x", 1) < 0 && errno == EINTR) {}
        pthread_join(l->ear, nullptr);
        close(l->stop[0]);
        close(l->stop[1]);
    }
    lock_drop(l);
}

// --- start with the session ---------------------------------------------------------------------------------------------

typedef struct { char *at; size_t len, cap; bool bad; } Text;

static void add(Text *t, const char *s, size_t n) {
    if (t->bad) return;
    if (t->len + n + 1 > t->cap) {
        size_t cap = (t->len + n + 1) * 2;
        char *more = realloc(t->at, cap);
        if (!more) { t->bad = true; return; }
        t->at = more;
        t->cap = cap;
    }
    memcpy(t->at + t->len, s, n);
    t->len += n;
    t->at[t->len] = 0;
}
static void say(Text *t, const char *s) { add(t, s, strlen(s)); }

static char test_home[64];

// For the tests: from now on the entries go below a folder of their own, or (0) to the user again, and the folder goes.
void buk_unix_start_in_test(uint32_t on) {
    if (on) { snprintf(test_home, sizeof test_home, "/tmp/buk-test-%d", (int)getpid()); return; }
    static const char *const parts[] = { "/Library/LaunchAgents", "/Library", "/.config/autostart", "/.config", "" };
    for (size_t i = 0; test_home[0] && i < sizeof parts / sizeof *parts; i++) {
        char dir[128];
        snprintf(dir, sizeof dir, "%s%s", test_home, parts[i]);
        rmdir(dir);
    }
    test_home[0] = 0;
}

static bool start_path(char *out, size_t cap, const char *name, bool make) {
    const char *home = test_home[0] ? test_home : getenv("HOME");
    char dir[PATH_MAX];
    int n;
#ifdef __APPLE__
    if (!home || !home[0]) return false;
    n = snprintf(dir, sizeof dir, "%s/Library/LaunchAgents", home);
    const char *end = ".plist";
#else
    const char *config = test_home[0] ? nullptr : getenv("XDG_CONFIG_HOME");
    if (config && config[0] == '/') n = snprintf(dir, sizeof dir, "%s/autostart", config);
    else if (home && home[0]) n = snprintf(dir, sizeof dir, "%s/.config/autostart", home);
    else return false;
    const char *end = ".desktop";
#endif
    if (n <= 0 || (size_t)n >= sizeof dir) return false;
    if (make) for (char *p = dir + 1;; p++) {
        if (*p && *p != '/') continue;
        char was = *p;
        *p = 0;
        if (mkdir(dir, 0755) != 0 && errno != EEXIST) return false;
        *p = was;
        if (!was) break;
    }
    n = snprintf(out, cap, "%s/%s%s", dir, name, end);
    return n > 0 && (size_t)n < cap;
}

#ifdef __APPLE__
static void xml(Text *t, const char *s) {
    for (; *s; s++) {
        if (*s == '&') say(t, "&amp;");
        else if (*s == '<') say(t, "&lt;");
        else if (*s == '>') say(t, "&gt;");
        else add(t, s, 1);
    }
}

static void entry(Text *t, const char *name, const char *args, const char *end) {
    say(t, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
           "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
           "<plist version=\"1.0\">\n<dict>\n\t<key>Label</key>\n\t<string>");
    xml(t, name);
    say(t, "</string>\n\t<key>ProgramArguments</key>\n\t<array>\n");
    for (; args < end; args += strlen(args) + 1) {
        say(t, "\t\t<string>");
        xml(t, args);
        say(t, "</string>\n");
    }
    say(t, "\t</array>\n\t<key>RunAtLoad</key>\n\t<true/>\n\t<key>ProcessType</key>\n\t<string>Interactive</string>\n"
           "\t<key>LimitLoadToSessionType</key>\n\t<string>Aqua</string>\n</dict>\n</plist>\n");
}

static bool turned_off(const char *text) {
    const char *key = strstr(text, "<key>Disabled</key>");
    if (!key) return false;
    key += strlen("<key>Disabled</key>");
    key += strspn(key, " \t\r\n");
    return strncmp(key, "<true/>", 7) == 0;
}
#else
static void entry(Text *t, const char *name, const char *args, const char *end) {
    say(t, "[Desktop Entry]\nType=Application\nVersion=1.0\nName=");
    say(t, name);
    say(t, "\nExec=");
    for (const char *a = args; a < end; a += strlen(a) + 1) {
        say(t, a == args ? "\"" : " \"");
        for (const char *c = a; *c; c++) {
            // Once for the quotes, and once more for a value of the file.
            if (*c == '\\') say(t, "\\\\\\\\");
            else if (*c == '"' || *c == '`' || *c == '$') { say(t, "\\\\"); add(t, c, 1); }
            else if (*c == '%') say(t, "%%");
            else add(t, c, 1);
        }
        say(t, "\"");
    }
    say(t, "\nTerminal=false\nX-GNOME-Autostart-enabled=true\n");
}

static bool turned_off(const char *text) {
    return strstr(text, "\nHidden=true") || strstr(text, "\nX-GNOME-Autostart-enabled=false");
}
#endif

static char *read_all(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return nullptr;
    Text t = {};
    char b[4096];
    for (size_t n; (n = fread(b, 1, sizeof b, f)) > 0;) add(&t, b, n);
    bool bad = ferror(f) || t.bad;
    fclose(f);
    if (bad) { free(t.at); errno = EIO; return nullptr; }
    if (!t.at) t.at = calloc(1, 1);
    return t.at;
}

// 1 on, 0 off, or the number of the error below 0. `name` ends with a zero.
int32_t buk_unix_start_on(const uint8_t *name) {
    char path[PATH_MAX];
    if (!start_path(path, sizeof path, (const char *)name, false)) return -ENOENT;
    char *text = read_all(path);
    if (!text) return errno == ENOENT || errno == ENOTDIR ? 0 : -errno;
    bool off = turned_off(text);
    free(text);
    return !off;
}

// Writes the entry `name` that runs `args` (the program first, each ended by a zero), or removes it. 0, or an error.
int32_t buk_unix_start_set(const uint8_t *name, const uint8_t *args, uint64_t n, uint32_t on) {
    char path[PATH_MAX], part[PATH_MAX];
    if (!start_path(path, sizeof path, (const char *)name, on != 0)) return errno ? errno : ENOENT;
    if (!on) return unlink(path) == 0 || errno == ENOENT || errno == ENOTDIR ? 0 : errno;
    if (n == 0 || args[n - 1] != 0) return EINVAL;
    Text t = {};
    entry(&t, (const char *)name, (const char *)args, (const char *)args + n);
    if (t.bad) { free(t.at); return ENOMEM; }
    int e = 0;
    // Whole or not at all: a half entry could stop the login from reading the folder.
    if (snprintf(part, sizeof part, "%s.new", path) >= (int)sizeof part) e = ENAMETOOLONG;
    FILE *f = e ? nullptr : fopen(part, "wb");
    if (!e && !f) e = errno;
    if (f) {
        if (fwrite(t.at, 1, t.len, f) != t.len) e = EIO;
        if (fclose(f) != 0 && !e) e = errno;
        if (!e && rename(part, path) != 0) e = errno;
        if (e) unlink(part);
    }
    free(t.at);
    return e;
}

// The text of the entry, for the tests; its length, 0 without one.
uint64_t buk_unix_start_text(const uint8_t *name, uint8_t *out, uint64_t cap) {
    char path[PATH_MAX];
    char *text = start_path(path, sizeof path, (const char *)name, false) ? read_all(path) : nullptr;
    size_t n = text ? strlen(text) : 0;
    if (n > cap) n = 0;
    if (n) memcpy(out, text, n);
    free(text);
    return n;
}

// --- the tray -----------------------------------------------------------------------------------------------------------

static char *next_text(char **at, const char *end) {
    char *s = *at;
    char *zero = s < end ? memchr(s, 0, (size_t)(end - s)) : nullptr;
    if (!zero) return nullptr;
    *at = zero + 1;
    return s;
}

bool buk_model_read(BukModel *m, const uint8_t *from, uint64_t n) {
    *m = (BukModel){};
    m->bytes = malloc(n + 1);
    m->items = calloc(n + 1, sizeof *m->items);
    if (!m->bytes || !m->items) goto bad;
    memcpy(m->bytes, from, n);
    char *at = m->bytes, *end = m->bytes + n;
    if (!(m->tip = next_text(&at, end))) goto bad;
    int32_t parent = -1;
    while (at < end) {
        if (end - at < 2) goto bad;
        BukItem *i = &m->items[m->len];
        i->kind = at[0];
        i->enabled = at[1] & 1;
        i->checked = at[1] & 2;
        i->parent = parent;
        at += 2;
        if (!(i->id = next_text(&at, end)) || !(i->text = next_text(&at, end))) goto bad;
        if (i->kind == 'e') {
            if (parent < 0) goto bad;
            i->parent = parent = m->items[parent].parent;
        }
        if (i->kind == 's') parent = m->len;
        m->len++;
    }
    if (parent == -1) return true;
bad:
    buk_model_drop(m);
    return false;
}

void buk_model_drop(BukModel *m) {
    free(m->bytes);
    free(m->items);
    *m = (BukModel){};
}

bool buk_model_same(const BukModel *a, const BukModel *b) {
    if (a->len != b->len) return false;
    for (int32_t i = 0; i < a->len; i++) {
        if (a->items[i].kind != b->items[i].kind || strcmp(a->items[i].id, b->items[i].id) != 0) return false;
    }
    return true;
}

void buk_events_push(BukEvents *q, int64_t kind, const char *id) {
    pthread_mutex_lock(&q->mu);
    if (q->len == q->cap) {
        uint32_t cap = q->cap ? q->cap * 2 : 8;
        BukEvent *more = realloc(q->at, cap * sizeof *more);
        if (more) { q->at = more; q->cap = cap; }
    }
    char *copy = strdup(id);
    if (copy && q->len < q->cap) q->at[q->len++] = (BukEvent){ kind, copy };
    else free(copy);
    pthread_mutex_unlock(&q->mu);
}

int64_t buk_events_pop(BukEvents *q, uint8_t *out, uint64_t cap) {
    pthread_mutex_lock(&q->mu);
    int64_t got = 0;
    if (q->len) {
        BukEvent e = q->at[0];
        memmove(q->at, q->at + 1, --q->len * sizeof e);
        size_t n = strlen(e.id);
        if (n > cap) n = cap;
        memcpy(out, e.id, n);
        got = e.kind | (int64_t)n << 8;
        free(e.id);
    }
    pthread_mutex_unlock(&q->mu);
    return got;
}

void buk_events_drop(BukEvents *q) {
    for (uint32_t i = 0; i < q->len; i++) free(q->at[i].id);
    free(q->at);
    pthread_mutex_destroy(&q->mu);
}
