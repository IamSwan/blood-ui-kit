// The fonts of the kit, inside the program: one file to ship, and nothing to install.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static const uint8_t f_text[] = {
#embed "../fonts/text.ttf"
};
static const uint8_t f_strong[] = {
#embed "../fonts/strong.ttf"
};
static const uint8_t f_title[] = {
#embed "../fonts/title.ttf"
};
static const uint8_t f_h1[] = {
#embed "../fonts/h1.ttf"
};
static const uint8_t f_h2[] = {
#embed "../fonts/h2.ttf"
};
static const uint8_t f_h3[] = {
#embed "../fonts/h3.ttf"
};
static const uint8_t f_bold[] = {
#embed "../fonts/bold.ttf"
};
static const uint8_t f_brand[] = {
#embed "../fonts/brand.ttf"
};
static const uint8_t f_icon17[] = {
#embed "../fonts/icon17.ttf"
};
static const uint8_t f_icon20[] = {
#embed "../fonts/icon20.ttf"
};
static const uint8_t f_icon24[] = {
#embed "../fonts/icon24.ttf"
};
static const uint8_t f_icon28[] = {
#embed "../fonts/icon28.ttf"
};

static const struct { const uint8_t *at; size_t len; } fonts[] = {
    { f_text, sizeof f_text }, { f_strong, sizeof f_strong }, { f_title, sizeof f_title }, { f_h1, sizeof f_h1 },
    { f_h2, sizeof f_h2 }, { f_h3, sizeof f_h3 }, { f_bold, sizeof f_bold }, { f_brand, sizeof f_brand },
    { f_icon17, sizeof f_icon17 }, { f_icon20, sizeof f_icon20 }, { f_icon24, sizeof f_icon24 },
    { f_icon28, sizeof f_icon28 },
};

// The length of font `i`, 0 past the last one; its bytes go to `out` when they fit.
uint64_t buk_font(uint32_t i, uint8_t *out, size_t cap) {
    if (i >= sizeof fonts / sizeof fonts[0]) return 0;
    if (out && cap >= fonts[i].len) memcpy(out, fonts[i].at, fonts[i].len);
    return fonts[i].len;
}
