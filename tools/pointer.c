// A mouse for a session of Wayland that has none, for linux-session.sh. Each line it reads, "<x> <y> <button>", is a click
// there: 272 the left button, 273 the right one. The screen is 1280 by 900.
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <wayland-client.h>
#include "wlr-virtual-pointer.h"

static struct zwlr_virtual_pointer_manager_v1 *manager;

static void global(void *data, struct wl_registry *all, uint32_t name, const char *kind, uint32_t version) {
    (void)data; (void)version;
    if (!strcmp(kind, zwlr_virtual_pointer_manager_v1_interface.name)) manager = wl_registry_bind(all, name, &zwlr_virtual_pointer_manager_v1_interface, 1);
}
static void gone(void *data, struct wl_registry *all, uint32_t name) { (void)data; (void)all; (void)name; }

static uint32_t now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static void rest(long ms) { nanosleep(&(struct timespec){ .tv_nsec = ms * 1000000 }, NULL); }

int main(void) {
    struct wl_display *screen = wl_display_connect(NULL);
    if (!screen) return 1;
    struct wl_registry *all = wl_display_get_registry(screen);
    wl_registry_add_listener(all, &(struct wl_registry_listener){ global, gone }, NULL);
    wl_display_roundtrip(screen);
    if (!manager) return 1;
    struct zwlr_virtual_pointer_v1 *mouse = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(manager, NULL);
    wl_display_roundtrip(screen);
    unsigned x, y, button;
    while (scanf("%u %u %u", &x, &y, &button) == 3) {
        zwlr_virtual_pointer_v1_motion_absolute(mouse, now(), x, y, 1280, 900);
        zwlr_virtual_pointer_v1_frame(mouse);
        wl_display_roundtrip(screen);
        rest(150);
        for (int down = 1; down >= 0; down--) {
            zwlr_virtual_pointer_v1_button(mouse, now(), button, (uint32_t)down);
            zwlr_virtual_pointer_v1_frame(mouse);
            wl_display_roundtrip(screen);
            rest(20);
        }
    }
    return 0;
}