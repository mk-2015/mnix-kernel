#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct fb_info {
    uint8_t *addr;
    uint64_t width;
    uint64_t height;
    uint64_t pitch;
    uint16_t bpp;
    uint8_t red_shift;
    uint8_t green_shift;
    uint8_t blue_shift;
};

bool fb_is_ready(void);
const struct fb_info *fb_get_info(void);
uint32_t fb_pack_color(uint8_t r, uint8_t g, uint8_t b);
void fb_put_pixel(uint64_t x, uint64_t y, uint32_t color);
void fb_clear(uint32_t color);