// What macOS and Linux share. Blood has no calls for these parts of the systems; everything an app sees stays in Blood.
#ifndef BUK_UNIX_H
#define BUK_UNIX_H
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Wakes the loop of the window. Any thread may call it.
void buk_unix_wake(void);

// One line of the menu, flat: `s` opens a menu in the menu and `e` ends it.
typedef struct {
    char kind;       // c command, k check, s submenu, e its end, - line
    bool enabled;
    bool checked;
    int32_t parent;  // the index of its submenu, -1 at the top
    char *id;
    char *text;
} BukItem;

typedef struct {
    char *bytes;
    char *tip;
    BukItem *items;
    int32_t len;
} BukModel;

// Reads what `TrayModel` packs. False when it is not whole.
bool buk_model_read(BukModel *m, const uint8_t *from, uint64_t n);
void buk_model_drop(BukModel *m);
// Whether the items of `a` can show `b`: the same kinds and ids, nested the same way.
bool buk_model_same(const BukModel *a, const BukModel *b);

typedef struct { int64_t kind; char *id; } BukEvent;   // kind: 1 click, 2 chosen, 3 notice
typedef struct {
    pthread_mutex_t mu;
    BukEvent *at;
    uint32_t len, cap;
} BukEvents;

void buk_events_push(BukEvents *q, int64_t kind, const char *id);
// Copies the id of the oldest event to `out`. Gives kind | length of the id << 8, 0 when there is none.
int64_t buk_events_pop(BukEvents *q, uint8_t *out, uint64_t cap);
void buk_events_drop(BukEvents *q);
#endif
