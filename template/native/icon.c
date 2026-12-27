// The icon of the app inside the program, for the tray of macOS and Linux: only a program of Windows has icons of its own.
#include <stdint.h>
#include <string.h>

static const uint8_t icon[] = {
#embed "../app.ico"
};

uint64_t app_icon_size(void) { return sizeof icon; }
void app_icon(uint8_t *out) { memcpy(out, icon, sizeof icon); }