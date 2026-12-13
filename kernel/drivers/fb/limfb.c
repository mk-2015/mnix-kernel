#include <boot/fb.h>
#include <dmg/dmg.h>
#include <fb/framebuffer.h>
#include <tty/tty.h>
#include <util.h>

__attribute__((used, section(".limine_requests")))
static volatile struct limine_framebuffer_request g_fb_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
    .revision = 0
};

static struct fb_info g_fb;
static bool g_fb_ready = false;

static size_t g_cols = 0;
static size_t g_rows = 0;
static size_t g_cx = 0;
static size_t g_cy = 0;
static uint32_t g_fg = 0;
static uint32_t g_bg = 0;
#define PSF2_MAGIC 0x864ab572U
#define FALLBACK_FONT_W 8U
#define FALLBACK_FONT_H 16U

struct psf2_header {
    uint32_t magic;
    uint32_t version;
    uint32_t headersize;
    uint32_t flags;
    uint32_t length;
    uint32_t charsize;
    uint32_t height;
    uint32_t width;
};

static size_t g_font_w = FALLBACK_FONT_W;
static size_t g_font_h = FALLBACK_FONT_H;
static const uint8_t *g_psf_glyphs = NULL;
static size_t g_psf_len = 0;
static size_t g_psf_charsize = 0;

/* Crisp 8x16 fallback glyphs for printable ASCII (0x20..0x7E) */
static const uint8_t g_fallback8x16[95][16] = {
    [' ' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00 },
    ['!' - 0x20] = { 0x00,0x00,0x18,0x3C,0x3C,0x3C,0x18,0x18,0x18,0x00,0x18,0x18,0x00,0x00,0x00,0x00 },
    ['"' - 0x20] = { 0x00,0x66,0x66,0x66,0x24,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00 },
    ['#' - 0x20] = { 0x00,0x00,0x00,0x6C,0x6C,0xFE,0x6C,0x6C,0x6C,0xFE,0x6C,0x6C,0x00,0x00,0x00,0x00 },
    ['$' - 0x20] = { 0x18,0x18,0x7C,0xC6,0xC2,0xC0,0x7C,0x06,0x06,0xC6,0xC6,0x7C,0x18,0x18,0x00,0x00 },
    ['%' - 0x20] = { 0x00,0x00,0x00,0x00,0xC6,0xCC,0x18,0x30,0x60,0xC6,0x00,0x00,0x00,0x00,0x00,0x00 },
    ['&' - 0x20] = { 0x00,0x00,0x38,0x6C,0x6C,0x38,0x76,0xDC,0xCC,0xCC,0xCC,0x76,0x00,0x00,0x00,0x00 },
    ['\'' - 0x20] = { 0x00,0x18,0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00 },
    ['(' - 0x20] = { 0x00,0x00,0x0C,0x18,0x30,0x30,0x30,0x30,0x30,0x30,0x18,0x0C,0x00,0x00,0x00,0x00 },
    [')' - 0x20] = { 0x00,0x00,0x30,0x18,0x0C,0x0C,0x0C,0x0C,0x0C,0x0C,0x18,0x30,0x00,0x00,0x00,0x00 },
    ['*' - 0x20] = { 0x00,0x00,0x00,0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00,0x00,0x00,0x00,0x00,0x00 },
    ['+' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00,0x00,0x00,0x00,0x00 },
    [',' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x18,0x30,0x00,0x00,0x00 },
    ['-' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00 },
    ['.' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00,0x00,0x00,0x00 },
    ['/' - 0x20] = { 0x00,0x00,0x00,0x06,0x0C,0x18,0x30,0x60,0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x00 },
    ['0' - 0x20] = { 0x00,0x00,0x7C,0xC6,0xCE,0xDE,0xF6,0xE6,0xC6,0xC6,0x7C,0x00,0x00,0x00,0x00,0x00 },
    ['1' - 0x20] = { 0x00,0x00,0x18,0x38,0x78,0x18,0x18,0x18,0x18,0x18,0x7E,0x00,0x00,0x00,0x00,0x00 },
    ['2' - 0x20] = { 0x00,0x00,0x7C,0xC6,0x06,0x0C,0x18,0x30,0x60,0xC0,0xFE,0x00,0x00,0x00,0x00,0x00 },
    ['3' - 0x20] = { 0x00,0x00,0x7C,0xC6,0x06,0x06,0x3C,0x06,0x06,0xC6,0x7C,0x00,0x00,0x00,0x00,0x00 },
    ['4' - 0x20] = { 0x00,0x00,0x0C,0x1C,0x3C,0x6C,0xCC,0xFE,0x0C,0x0C,0x1E,0x00,0x00,0x00,0x00,0x00 },
    ['5' - 0x20] = { 0x00,0x00,0xFE,0xC0,0xC0,0xFC,0x06,0x06,0x06,0xC6,0x7C,0x00,0x00,0x00,0x00,0x00 },
    ['6' - 0x20] = { 0x00,0x00,0x38,0x60,0xC0,0xFC,0xC6,0xC6,0xC6,0xC6,0x7C,0x00,0x00,0x00,0x00,0x00 },
    ['7' - 0x20] = { 0x00,0x00,0xFE,0xC6,0x06,0x0C,0x18,0x30,0x30,0x30,0x30,0x00,0x00,0x00,0x00,0x00 },
    ['8' - 0x20] = { 0x00,0x00,0x7C,0xC6,0xC6,0xC6,0x7C,0xC6,0xC6,0xC6,0x7C,0x00,0x00,0x00,0x00,0x00 },
    ['9' - 0x20] = { 0x00,0x00,0x7C,0xC6,0xC6,0xC6,0x7E,0x06,0x0C,0x18,0x70,0x00,0x00,0x00,0x00,0x00 },
    [':' - 0x20] = { 0x00,0x00,0x00,0x00,0x18,0x18,0x00,0x00,0x00,0x18,0x18,0x00,0x00,0x00,0x00,0x00 },
    [';' - 0x20] = { 0x00,0x00,0x00,0x00,0x18,0x18,0x00,0x00,0x00,0x18,0x18,0x30,0x00,0x00,0x00,0x00 },
    ['<' - 0x20] = { 0x00,0x00,0x00,0x06,0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x06,0x00,0x00,0x00,0x00 },
    ['=' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0x7E,0x00,0x00,0x7E,0x00,0x00,0x00,0x00,0x00,0x00,0x00 },
    ['>' - 0x20] = { 0x00,0x00,0x00,0x60,0x30,0x18,0x0C,0x06,0x0C,0x18,0x30,0x60,0x00,0x00,0x00,0x00 },
    ['?' - 0x20] = { 0x00,0x00,0x7C,0xC6,0xC6,0x0C,0x18,0x18,0x18,0x00,0x18,0x00,0x00,0x00,0x00,0x00 },
    ['@' - 0x20] = { 0x00,0x00,0x7C,0xC6,0xC6,0xDE,0xDE,0xDE,0xDC,0xC0,0x7C,0x00,0x00,0x00,0x00,0x00 },
    ['A' - 0x20] = { 0x00,0x00,0x10,0x38,0x6C,0xC6,0xC6,0xFE,0xC6,0xC6,0xC6,0x00,0x00,0x00,0x00,0x00 },
    ['B' - 0x20] = { 0x00,0x00,0xFC,0x66,0x66,0x66,0x7C,0x66,0x66,0x66,0xFC,0x00,0x00,0x00,0x00,0x00 },
    ['C' - 0x20] = { 0x00,0x00,0x3C,0x66,0xC2,0xC0,0xC0,0xC0,0xC2,0x66,0x3C,0x00,0x00,0x00,0x00,0x00 },
    ['D' - 0x20] = { 0x00,0x00,0xF8,0x6C,0x66,0x66,0x66,0x66,0x66,0x6C,0xF8,0x00,0x00,0x00,0x00,0x00 },
    ['E' - 0x20] = { 0x00,0x00,0xFE,0x66,0x62,0x68,0x78,0x68,0x60,0x66,0xFE,0x00,0x00,0x00,0x00,0x00 },
    ['F' - 0x20] = { 0x00,0x00,0xFE,0x66,0x62,0x68,0x78,0x68,0x60,0x60,0xF0,0x00,0x00,0x00,0x00,0x00 },
    ['G' - 0x20] = { 0x00,0x00,0x3C,0x66,0xC2,0xC0,0xC0,0xDE,0xC6,0x66,0x3A,0x00,0x00,0x00,0x00,0x00 },
    ['H' - 0x20] = { 0x00,0x00,0xC6,0xC6,0xC6,0xC6,0xFE,0xC6,0xC6,0xC6,0xC6,0x00,0x00,0x00,0x00,0x00 },
    ['I' - 0x20] = { 0x00,0x00,0x3C,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x3C,0x00,0x00,0x00,0x00,0x00 },
    ['J' - 0x20] = { 0x00,0x00,0x1E,0x0C,0x0C,0x0C,0x0C,0x0C,0xCC,0xCC,0x78,0x00,0x00,0x00,0x00,0x00 },
    ['K' - 0x20] = { 0x00,0x00,0xE6,0x66,0x6C,0x78,0x70,0x78,0x6C,0x66,0xE6,0x00,0x00,0x00,0x00,0x00 },
    ['L' - 0x20] = { 0x00,0x00,0xF0,0x60,0x60,0x60,0x60,0x60,0x62,0x66,0xFE,0x00,0x00,0x00,0x00,0x00 },
    ['M' - 0x20] = { 0x00,0x00,0xC6,0xEE,0xFE,0xFE,0xD6,0xC6,0xC6,0xC6,0xC6,0x00,0x00,0x00,0x00,0x00 },
    ['N' - 0x20] = { 0x00,0x00,0xC6,0xE6,0xF6,0xFE,0xDE,0xCE,0xC6,0xC6,0xC6,0x00,0x00,0x00,0x00,0x00 },
    ['O' - 0x20] = { 0x00,0x00,0x7C,0xC6,0xC6,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00,0x00,0x00,0x00,0x00 },
    ['P' - 0x20] = { 0x00,0x00,0xFC,0x66,0x66,0x66,0x7C,0x60,0x60,0x60,0xF0,0x00,0x00,0x00,0x00,0x00 },
    ['Q' - 0x20] = { 0x00,0x00,0x7C,0xC6,0xC6,0xC6,0xC6,0xC6,0xD6,0xDE,0x7C,0x0C,0x0E,0x00,0x00,0x00 },
    ['R' - 0x20] = { 0x00,0x00,0xFC,0x66,0x66,0x66,0x7C,0x6C,0x66,0x66,0xE6,0x00,0x00,0x00,0x00,0x00 },
    ['S' - 0x20] = { 0x00,0x00,0x7C,0xC6,0xC6,0x60,0x38,0x0C,0xC6,0xC6,0x7C,0x00,0x00,0x00,0x00,0x00 },
    ['T' - 0x20] = { 0x00,0x00,0x7E,0x5A,0x18,0x18,0x18,0x18,0x18,0x18,0x3C,0x00,0x00,0x00,0x00,0x00 },
    ['U' - 0x20] = { 0x00,0x00,0xC6,0xC6,0xC6,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00,0x00,0x00,0x00,0x00 },
    ['V' - 0x20] = { 0x00,0x00,0xC6,0xC6,0xC6,0xC6,0xC6,0x6C,0x6C,0x38,0x10,0x00,0x00,0x00,0x00,0x00 },
    ['W' - 0x20] = { 0x00,0x00,0xC6,0xC6,0xC6,0xC6,0xD6,0xFE,0xFE,0xEE,0xC6,0x00,0x00,0x00,0x00,0x00 },
    ['X' - 0x20] = { 0x00,0x00,0xC6,0xC6,0x6C,0x38,0x38,0x38,0x6C,0xC6,0xC6,0x00,0x00,0x00,0x00,0x00 },
    ['Y' - 0x20] = { 0x00,0x00,0x66,0x66,0x66,0x66,0x3C,0x18,0x18,0x18,0x3C,0x00,0x00,0x00,0x00,0x00 },
    ['Z' - 0x20] = { 0x00,0x00,0xFE,0xC6,0x86,0x0C,0x18,0x30,0x60,0xC2,0xFE,0x00,0x00,0x00,0x00,0x00 },
    ['[' - 0x20] = { 0x00,0x00,0x3C,0x30,0x30,0x30,0x30,0x30,0x30,0x30,0x30,0x3C,0x00,0x00,0x00,0x00 },
    ['\\' - 0x20] = { 0x00,0x00,0x00,0xC0,0x60,0x30,0x18,0x0C,0x06,0x00,0x00,0x00,0x00,0x00,0x00,0x00 },
    [']' - 0x20] = { 0x00,0x00,0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00,0x00,0x00,0x00 },
    ['^' - 0x20] = { 0x00,0x10,0x38,0x6C,0xC6,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00 },
    ['_' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF,0x00,0x00,0x00 },
    ['`' - 0x20] = { 0x00,0x30,0x18,0x0C,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00 },
    ['a' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0x78,0x0C,0x7C,0xCC,0xCC,0x76,0x00,0x00,0x00,0x00,0x00 },
    ['b' - 0x20] = { 0x00,0x00,0xE0,0x60,0x60,0x7C,0x66,0x66,0x66,0x66,0xDC,0x00,0x00,0x00,0x00,0x00 },
    ['c' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0x7C,0xC6,0xC0,0xC0,0xC6,0x7C,0x00,0x00,0x00,0x00,0x00 },
    ['d' - 0x20] = { 0x00,0x00,0x1C,0x0C,0x0C,0x7C,0xCC,0xCC,0xCC,0xCC,0x76,0x00,0x00,0x00,0x00,0x00 },
    ['e' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0x7C,0xC6,0xFE,0xC0,0xC6,0x7C,0x00,0x00,0x00,0x00,0x00 },
    ['f' - 0x20] = { 0x00,0x00,0x38,0x6C,0x64,0x60,0xF0,0x60,0x60,0x60,0xF0,0x00,0x00,0x00,0x00,0x00 },
    ['g' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0x76,0xCC,0xCC,0xCC,0x7C,0x0C,0xCC,0x78,0x00,0x00,0x00 },
    ['h' - 0x20] = { 0x00,0x00,0xE0,0x60,0x60,0x6C,0x76,0x66,0x66,0x66,0xE6,0x00,0x00,0x00,0x00,0x00 },
    ['i' - 0x20] = { 0x00,0x00,0x18,0x18,0x00,0x38,0x18,0x18,0x18,0x18,0x3C,0x00,0x00,0x00,0x00,0x00 },
    ['j' - 0x20] = { 0x00,0x00,0x06,0x06,0x00,0x0E,0x06,0x06,0x06,0x66,0x66,0x3C,0x00,0x00,0x00,0x00 },
    ['k' - 0x20] = { 0x00,0x00,0xE0,0x60,0x60,0x66,0x6C,0x78,0x6C,0x66,0xE6,0x00,0x00,0x00,0x00,0x00 },
    ['l' - 0x20] = { 0x00,0x00,0x38,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x3C,0x00,0x00,0x00,0x00,0x00 },
    ['m' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0xEC,0xFE,0xD6,0xD6,0xD6,0xC6,0x00,0x00,0x00,0x00,0x00 },
    ['n' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0xDC,0x66,0x66,0x66,0x66,0x66,0x00,0x00,0x00,0x00,0x00 },
    ['o' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0x7C,0xC6,0xC6,0xC6,0xC6,0x7C,0x00,0x00,0x00,0x00,0x00 },
    ['p' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0xDC,0x66,0x66,0x66,0x66,0x7C,0x60,0xF0,0x00,0x00,0x00 },
    ['q' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0x76,0xCC,0xCC,0xCC,0xCC,0x7C,0x0C,0x1E,0x00,0x00,0x00 },
    ['r' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0xDC,0x76,0x66,0x60,0x60,0xF0,0x00,0x00,0x00,0x00,0x00 },
    ['s' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0x7C,0xC6,0x60,0x38,0xC6,0x7C,0x00,0x00,0x00,0x00,0x00 },
    ['t' - 0x20] = { 0x00,0x00,0x10,0x30,0x30,0xFC,0x30,0x30,0x30,0x36,0x1C,0x00,0x00,0x00,0x00,0x00 },
    ['u' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0xCC,0xCC,0xCC,0xCC,0xCC,0x76,0x00,0x00,0x00,0x00,0x00 },
    ['v' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0xC6,0xC6,0xC6,0x6C,0x38,0x10,0x00,0x00,0x00,0x00,0x00 },
    ['w' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0xC6,0xC6,0xD6,0xFE,0xFE,0x6C,0x00,0x00,0x00,0x00,0x00 },
    ['x' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0xC6,0x6C,0x38,0x38,0x6C,0xC6,0x00,0x00,0x00,0x00,0x00 },
    ['y' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0xC6,0xC6,0xC6,0xC6,0x7E,0x06,0x0C,0x78,0x00,0x00,0x00 },
    ['z' - 0x20] = { 0x00,0x00,0x00,0x00,0x00,0xFE,0xCC,0x18,0x30,0x66,0xFE,0x00,0x00,0x00,0x00,0x00 },
    ['{' - 0x20] = { 0x00,0x00,0x0E,0x18,0x18,0x18,0x70,0x18,0x18,0x18,0x18,0x0E,0x00,0x00,0x00,0x00 },
    ['|' - 0x20] = { 0x00,0x00,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x00,0x00,0x00,0x00 },
    ['}' - 0x20] = { 0x00,0x00,0x70,0x18,0x18,0x18,0x0E,0x18,0x18,0x18,0x18,0x70,0x00,0x00,0x00,0x00 },
    ['~' - 0x20] = { 0x00,0x00,0x76,0xDC,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00 },
};

static bool fb_load_psf2(const uint8_t *blob, size_t blob_size)
{
    if (!blob || blob_size < sizeof(struct psf2_header)) {
        return false;
    }

    const struct psf2_header *hdr = (const struct psf2_header *)blob;
    if (hdr->magic != PSF2_MAGIC || hdr->width == 0 || hdr->height == 0 ||
        hdr->length == 0 || hdr->charsize == 0) {
        return false;
    }

    size_t min_bytes = (hdr->width + 7U) / 8U;
    if (hdr->charsize < min_bytes * hdr->height) {
        return false;
    }
    if ((uint64_t)hdr->headersize + ((uint64_t)hdr->length * (uint64_t)hdr->charsize) > blob_size) {
        return false;
    }

    g_psf_glyphs = blob + hdr->headersize;
    g_psf_len = hdr->length;
    g_psf_charsize = hdr->charsize;
    g_font_w = hdr->width;
    g_font_h = hdr->height;
    return true;
}

static void fb_init_font(const uint8_t *psf_blob, size_t psf_size)
{
    if (!fb_load_psf2(psf_blob, psf_size)) {
        g_psf_glyphs = NULL;
        g_psf_len = 0;
        g_psf_charsize = 0;
        g_font_w = FALLBACK_FONT_W;
        g_font_h = FALLBACK_FONT_H;
    }
}

struct limine_framebuffer *fb_get_primary(void)
{
    if (!g_fb_request.response || g_fb_request.response->framebuffer_count == 0) {
        return NULL;
    }
    return g_fb_request.response->framebuffers[0];
}

bool fb_is_ready(void)
{
    return g_fb_ready;
}

const struct fb_info *fb_get_info(void)
{
    return g_fb_ready ? &g_fb : NULL;
}

uint32_t fb_pack_color(uint8_t r, uint8_t g, uint8_t b)
{
    return ((uint32_t)r << g_fb.red_shift) |
           ((uint32_t)g << g_fb.green_shift) |
           ((uint32_t)b << g_fb.blue_shift);
}

void fb_put_pixel(uint64_t x, uint64_t y, uint32_t color)
{
    if (!g_fb_ready || !g_fb.addr || x >= g_fb.width || y >= g_fb.height) {
        return;
    }

    uint8_t *row = g_fb.addr + (y * g_fb.pitch);
    if (g_fb.bpp == 32) {
        *((volatile uint32_t *)(row + (x * 4U))) = color;
    } else if (g_fb.bpp == 24) {
        uint8_t *p = row + (x * 3U);
        p[0] = (uint8_t)(color & 0xffU);
        p[1] = (uint8_t)((color >> 8) & 0xffU);
        p[2] = (uint8_t)((color >> 16) & 0xffU);
    }
}

void fb_fill_rect(uint64_t x, uint64_t y, uint64_t w, uint64_t h, uint32_t color)
{
    if (!g_fb_ready || !g_fb.addr || x >= g_fb.width || y >= g_fb.height || w == 0 || h == 0) {
        return;
    }

    uint64_t x_end = x + w;
    uint64_t y_end = y + h;
    if (x_end > g_fb.width) {
        x_end = g_fb.width;
    }
    if (y_end > g_fb.height) {
        y_end = g_fb.height;
    }

    for (uint64_t py = y; py < y_end; py++) {
        uint8_t *row = g_fb.addr + (py * g_fb.pitch);
        if (g_fb.bpp == 32) {
            volatile uint32_t *px = (volatile uint32_t *)row;
            for (uint64_t px_x = x; px_x < x_end; px_x++) {
                px[px_x] = color;
            }
        } else if (g_fb.bpp == 24) {
            for (uint64_t px_x = x; px_x < x_end; px_x++) {
                uint8_t *p = row + (px_x * 3U);
                p[0] = (uint8_t)(color & 0xffU);
                p[1] = (uint8_t)((color >> 8) & 0xffU);
                p[2] = (uint8_t)((color >> 16) & 0xffU);
            }
        }
    }
}

void fb_clear(uint32_t color)
{
    fb_fill_rect(0, 0, g_fb.width, g_fb.height, color);
}

static void fb_draw_glyph(size_t col, size_t row, unsigned char ch)
{
    if (col >= g_cols || row >= g_rows || g_font_w == 0 || g_font_h == 0) {
        return;
    }

    uint64_t base_x = (uint64_t)col * g_font_w;
    uint64_t base_y = (uint64_t)row * g_font_h;
    size_t row_stride = (g_font_w + 7U) / 8U;

    if (g_psf_glyphs) {
        size_t glyph_idx = (ch < g_psf_len) ? (size_t)ch : 0U;
        const uint8_t *glyph = g_psf_glyphs + (glyph_idx * g_psf_charsize);

        for (size_t gy = 0; gy < g_font_h; gy++) {
            const uint8_t *row_bytes = glyph + (gy * row_stride);
            for (size_t gx = 0; gx < g_font_w; gx++) {
                uint8_t byte_val = row_bytes[gx / 8U];
                uint8_t mask = (uint8_t)(0x80U >> (gx % 8U));
                uint32_t px_color = (byte_val & mask) ? g_fg : g_bg;
                fb_put_pixel(base_x + gx, base_y + gy, px_color);
            }
        }
        return;
    }

    const uint8_t *glyph = (ch >= 0x20U && ch <= 0x7EU)
                               ? g_fallback8x16[ch - 0x20U]
                               : g_fallback8x16['?' - 0x20U];

    for (size_t gy = 0; gy < g_font_h; gy++) {
        uint8_t bits = glyph[gy];
        for (size_t gx = 0; gx < g_font_w; gx++) {
            uint8_t mask = (uint8_t)(0x80U >> gx);
            uint32_t px_color = (bits & mask) ? g_fg : g_bg;
            fb_put_pixel(base_x + gx, base_y + gy, px_color);
        }
    }
}

#define ANSI_MAX_PARAMS 16U

enum ansi_state {
    ANSI_NORMAL = 0,
    ANSI_ESC,
    ANSI_CSI,
};

static enum ansi_state g_ansi_state = ANSI_NORMAL;
static int g_ansi_params[ANSI_MAX_PARAMS];
static size_t g_ansi_param_count = 0;
static bool g_ansi_param_started = false;
static bool g_ansi_private = false; /* e.g. '?' */

static size_t g_saved_cx = 0;
static size_t g_saved_cy = 0;
static bool g_bold = false;
static bool g_inverse = false;
static int g_fg_code = -1; /* -1 = default */
static int g_bg_code = -1; /* -1 = default */

static uint32_t fb_default_fg(void)
{
    return fb_pack_color(220, 224, 232);
}

static uint32_t fb_default_bg(void)
{
    return fb_pack_color(0, 0, 0);
}

static uint32_t fb_ansi_color_rgb(int idx, bool bright)
{
    /* Standard 8 ANSI colors */
    static const uint8_t base_rgb[8][3] = {
        { 0,   0,   0   }, /* 0 black */
        { 180, 40,  40  }, /* 1 red */
        { 40,  160, 60  }, /* 2 green */
        { 190, 150, 40  }, /* 3 yellow */
        { 50,  100, 200 }, /* 4 blue */
        { 165, 65,  175 }, /* 5 magenta */
        { 45,  165, 175 }, /* 6 cyan */
        { 195, 200, 205 }, /* 7 white */
    };
    static const uint8_t bright_rgb[8][3] = {
        { 90,  95,  105 }, /* 8 bright black / gray */
        { 235, 75,  75  }, /* 9 bright red */
        { 75,  215, 95  }, /* 10 bright green */
        { 240, 205, 75  }, /* 11 bright yellow */
        { 95,  150, 250 }, /* 12 bright blue */
        { 215, 110, 225 }, /* 13 bright magenta */
        { 85,  215, 225 }, /* 14 bright cyan */
        { 245, 248, 252 }, /* 15 bright white */
    };

    if (idx < 0 || idx > 7) {
        return fb_default_fg();
    }
    const uint8_t (*tbl)[3] = bright ? bright_rgb : base_rgb;
    return fb_pack_color(tbl[idx][0], tbl[idx][1], tbl[idx][2]);
}

static void fb_update_effective_colors(void)
{
    uint32_t fg = (g_fg_code >= 0)
                      ? fb_ansi_color_rgb(g_fg_code, g_bold)
                      : (g_bold ? fb_pack_color(250, 252, 255) : fb_default_fg());
    uint32_t bg = (g_bg_code >= 0)
                      ? fb_ansi_color_rgb(g_bg_code, false)
                      : fb_default_bg();

    if (g_inverse) {
        g_fg = bg;
        g_bg = fg;
    } else {
        g_fg = fg;
        g_bg = bg;
    }
}

static void fb_reset_sgr(void)
{
    g_bold = false;
    g_inverse = false;
    g_fg_code = -1;
    g_bg_code = -1;
    fb_update_effective_colors();
}

static void fb_reset_parser(void)
{
    g_ansi_state = ANSI_NORMAL;
    g_ansi_param_count = 0;
    g_ansi_param_started = false;
    g_ansi_private = false;
    for (size_t i = 0; i < ANSI_MAX_PARAMS; i++) {
        g_ansi_params[i] = 0;
    }
}

static void fb_clear_screen_and_home(void)
{
    fb_clear(g_bg);
    g_cx = 0;
    g_cy = 0;
}

static void fb_erase_line_range(size_t row, size_t start_col, size_t end_col_excl)
{
    if (row >= g_rows || g_cols == 0) {
        return;
    }
    if (start_col >= g_cols) {
        return;
    }
    if (end_col_excl > g_cols) {
        end_col_excl = g_cols;
    }
    if (start_col >= end_col_excl) {
        return;
    }

    fb_fill_rect((uint64_t)start_col * g_font_w,
                 (uint64_t)row * g_font_h,
                 (uint64_t)(end_col_excl - start_col) * g_font_w,
                 g_font_h,
                 g_bg);
}

static void fb_scroll_range_up(size_t top_row, size_t bot_row_excl, size_t lines)
{
    if (g_rows == 0 || g_cols == 0 || !g_fb.addr || lines == 0) {
        return;
    }
    if (top_row >= bot_row_excl || bot_row_excl > g_rows) {
        return;
    }

    size_t region_lines = bot_row_excl - top_row;
    if (lines >= region_lines) {
        fb_fill_rect(0,
                     (uint64_t)top_row * g_font_h,
                     (uint64_t)g_cols * g_font_w,
                     (uint64_t)region_lines * g_font_h,
                     g_bg);
        return;
    }

    uint64_t row_bytes = (uint64_t)g_font_h * g_fb.pitch;
    uint64_t move_lines = (uint64_t)(region_lines - lines);
    uint8_t *dst = g_fb.addr + ((uint64_t)top_row * row_bytes);
    const uint8_t *src = g_fb.addr + ((uint64_t)(top_row + lines) * row_bytes);
    k_memcpy(dst, src, (size_t)(move_lines * row_bytes));

    size_t clear_start = bot_row_excl - lines;
    fb_fill_rect(0,
                 (uint64_t)clear_start * g_font_h,
                 (uint64_t)g_cols * g_font_w,
                 (uint64_t)lines * g_font_h,
                 g_bg);
}

static void fb_scroll_range_down(size_t top_row, size_t bot_row_excl, size_t lines)
{
    if (g_rows == 0 || g_cols == 0 || !g_fb.addr || lines == 0) {
        return;
    }
    if (top_row >= bot_row_excl || bot_row_excl > g_rows) {
        return;
    }

    size_t region_lines = bot_row_excl - top_row;
    if (lines >= region_lines) {
        fb_fill_rect(0,
                     (uint64_t)top_row * g_font_h,
                     (uint64_t)g_cols * g_font_w,
                     (uint64_t)region_lines * g_font_h,
                     g_bg);
        return;
    }

    uint64_t row_bytes = (uint64_t)g_font_h * g_fb.pitch;
    size_t move_lines = region_lines - lines;

    /* Copy row-by-row from bottom up so overlapping regions never overwrite unread rows */
    for (size_t i = move_lines; i > 0; i--) {
        size_t idx = i - 1U;
        uint8_t *dst = g_fb.addr + ((uint64_t)(top_row + idx + lines) * row_bytes);
        const uint8_t *src = g_fb.addr + ((uint64_t)(top_row + idx) * row_bytes);
        k_memcpy(dst, src, (size_t)row_bytes);
    }

    fb_fill_rect(0,
                 (uint64_t)top_row * g_font_h,
                 (uint64_t)g_cols * g_font_w,
                 (uint64_t)lines * g_font_h,
                 g_bg);
}

static void fb_scroll_one_row(void)
{
    fb_scroll_range_up(0, g_rows, 1);
    uint64_t total_text_h = (uint64_t)g_rows * g_font_h;
    if (total_text_h < g_fb.height) {
        fb_fill_rect(0, total_text_h, g_fb.width, g_fb.height - total_text_h, g_bg);
    }
}

static int fb_csi_param(size_t idx, int default_val, int min_val)
{
    if (idx >= g_ansi_param_count || !g_ansi_param_started) {
        return default_val;
    }
    int v = g_ansi_params[idx];
    if (v <= 0 && default_val > 0) {
        v = default_val;
    }
    if (v < min_val) {
        v = min_val;
    }
    return v;
}

static void fb_handle_sgr(void)
{
    size_t count = g_ansi_param_started ? g_ansi_param_count : 1U;
    if (count > ANSI_MAX_PARAMS) {
        count = ANSI_MAX_PARAMS;
    }

    for (size_t i = 0; i < count; i++) {
        int code = g_ansi_param_started ? g_ansi_params[i] : 0;

        if (code == 0) {
            fb_reset_sgr();
        } else if (code == 1) {
            g_bold = true;
            fb_update_effective_colors();
        } else if (code == 7) {
            g_inverse = true;
            fb_update_effective_colors();
        } else if (code == 22) {
            g_bold = false;
            fb_update_effective_colors();
        } else if (code == 27) {
            g_inverse = false;
            fb_update_effective_colors();
        } else if (code >= 30 && code <= 37) {
            g_fg_code = code - 30;
            fb_update_effective_colors();
        } else if (code == 39) {
            g_fg_code = -1;
            fb_update_effective_colors();
        } else if (code >= 40 && code <= 47) {
            g_bg_code = code - 40;
            fb_update_effective_colors();
        } else if (code == 49) {
            g_bg_code = -1;
            fb_update_effective_colors();
        } else if (code >= 90 && code <= 97) {
            g_bold = true;
            g_fg_code = code - 90;
            fb_update_effective_colors();
        } else if (code >= 100 && code <= 107) {
            g_bg_code = code - 100;
            fb_update_effective_colors();
        }
    }
}

static void fb_handle_csi(char final_ch)
{
    if (g_cols == 0 || g_rows == 0) {
        return;
    }

    switch (final_ch) {
    case 'A': { /* Cursor Up */
        int n = fb_csi_param(0, 1, 1);
        g_cy = ((size_t)n > g_cy) ? 0 : (g_cy - (size_t)n);
        break;
    }
    case 'B': /* Cursor Down */
    case 'e': {
        int n = fb_csi_param(0, 1, 1);
        size_t next = g_cy + (size_t)n;
        g_cy = (next >= g_rows) ? (g_rows - 1U) : next;
        break;
    }
    case 'C': /* Cursor Forward */
    case 'a': {
        int n = fb_csi_param(0, 1, 1);
        size_t next = g_cx + (size_t)n;
        g_cx = (next >= g_cols) ? (g_cols - 1U) : next;
        break;
    }
    case 'D': { /* Cursor Back */
        int n = fb_csi_param(0, 1, 1);
        g_cx = ((size_t)n > g_cx) ? 0 : (g_cx - (size_t)n);
        break;
    }
    case 'E': { /* Cursor Next Line */
        int n = fb_csi_param(0, 1, 1);
        size_t next = g_cy + (size_t)n;
        g_cy = (next >= g_rows) ? (g_rows - 1U) : next;
        g_cx = 0;
        break;
    }
    case 'F': { /* Cursor Previous Line */
        int n = fb_csi_param(0, 1, 1);
        g_cy = ((size_t)n > g_cy) ? 0 : (g_cy - (size_t)n);
        g_cx = 0;
        break;
    }
    case 'G': /* Cursor Horizontal Absolute */
    case '`': {
        int col = fb_csi_param(0, 1, 1) - 1;
        if (col < 0) {
            col = 0;
        }
        g_cx = ((size_t)col >= g_cols) ? (g_cols - 1U) : (size_t)col;
        break;
    }
    case 'd': { /* Vertical Line Position Absolute */
        int row = fb_csi_param(0, 1, 1) - 1;
        if (row < 0) {
            row = 0;
        }
        g_cy = ((size_t)row >= g_rows) ? (g_rows - 1U) : (size_t)row;
        break;
    }
    case 'H': /* Cursor Position */
    case 'f': {
        int row = fb_csi_param(0, 1, 1) - 1;
        int col = fb_csi_param(1, 1, 1) - 1;
        if (row < 0) {
            row = 0;
        }
        if (col < 0) {
            col = 0;
        }
        g_cy = ((size_t)row >= g_rows) ? (g_rows - 1U) : (size_t)row;
        g_cx = ((size_t)col >= g_cols) ? (g_cols - 1U) : (size_t)col;
        break;
    }
    case 'J': { /* Erase in Display */
        int mode = g_ansi_param_started ? g_ansi_params[0] : 0;
        if (mode == 2 || mode == 3) {
            fb_clear(g_bg);
            if (mode == 2) {
                g_cx = 0;
                g_cy = 0;
            }
        } else if (mode == 0) {
            fb_erase_line_range(g_cy, g_cx, g_cols);
            if (g_cy + 1U < g_rows) {
                fb_fill_rect(0,
                             (uint64_t)(g_cy + 1U) * g_font_h,
                             (uint64_t)g_cols * g_font_w,
                             (uint64_t)(g_rows - (g_cy + 1U)) * g_font_h,
                             g_bg);
            }
        } else if (mode == 1) {
            if (g_cy > 0) {
                fb_fill_rect(0,
                             0,
                             (uint64_t)g_cols * g_font_w,
                             (uint64_t)g_cy * g_font_h,
                             g_bg);
            }
            fb_erase_line_range(g_cy, 0, g_cx + 1U);
        }
        break;
    }
    case 'K': { /* Erase in Line */
        int mode = g_ansi_param_started ? g_ansi_params[0] : 0;
        if (mode == 0) {
            fb_erase_line_range(g_cy, g_cx, g_cols);
        } else if (mode == 1) {
            fb_erase_line_range(g_cy, 0, g_cx + 1U);
        } else if (mode == 2) {
            fb_erase_line_range(g_cy, 0, g_cols);
        }
        break;
    }
    case 'L': { /* Insert Lines */
        int n = fb_csi_param(0, 1, 1);
        fb_scroll_range_down(g_cy, g_rows, (size_t)n);
        break;
    }
    case 'M': { /* Delete Lines */
        int n = fb_csi_param(0, 1, 1);
        fb_scroll_range_up(g_cy, g_rows, (size_t)n);
        break;
    }
    case 's': /* Save Cursor */
        g_saved_cx = g_cx;
        g_saved_cy = g_cy;
        break;
    case 'u': /* Restore Cursor */
        g_cx = (g_saved_cx < g_cols) ? g_saved_cx : (g_cols - 1U);
        g_cy = (g_saved_cy < g_rows) ? g_saved_cy : (g_rows - 1U);
        break;
    case 'm': /* SGR */
        fb_handle_sgr();
        break;
    default:
        break;
    }
}

static void fb_handle_esc(char ch)
{
    switch (ch) {
    case '[':
        g_ansi_state = ANSI_CSI;
        g_ansi_param_count = 0;
        g_ansi_param_started = false;
        g_ansi_private = false;
        for (size_t i = 0; i < ANSI_MAX_PARAMS; i++) {
            g_ansi_params[i] = 0;
        }
        return;
    case 'c': /* Full terminal reset */
        fb_reset_parser();
        fb_reset_sgr();
        g_saved_cx = 0;
        g_saved_cy = 0;
        fb_clear_screen_and_home();
        return;
    case '7': /* Save cursor */
        g_saved_cx = g_cx;
        g_saved_cy = g_cy;
        fb_reset_parser();
        return;
    case '8': /* Restore cursor */
        g_cx = (g_saved_cx < g_cols) ? g_saved_cx : (g_cols - 1U);
        g_cy = (g_saved_cy < g_rows) ? g_saved_cy : (g_rows - 1U);
        fb_reset_parser();
        return;
    case 'D': /* Index (move down, scroll if at bottom) */
        if (g_cy + 1U >= g_rows) {
            fb_scroll_one_row();
        } else {
            g_cy++;
        }
        fb_reset_parser();
        return;
    case 'E': /* Next line */
        g_cx = 0;
        if (g_cy + 1U >= g_rows) {
            fb_scroll_one_row();
        } else {
            g_cy++;
        }
        fb_reset_parser();
        return;
    case 'M': /* Reverse index (move up, scroll down if at top) */
        if (g_cy == 0) {
            fb_scroll_range_down(0, g_rows, 1);
        } else {
            g_cy--;
        }
        fb_reset_parser();
        return;
    default:
        fb_reset_parser();
        return;
    }
}

static void fb_putc_cell(char c)
{
    unsigned char uc = (unsigned char)c;

    /* Allow immediate control characters inside sequences */
    if (uc == '\r') {
        g_cx = 0;
        return;
    }
    if (uc == '\n') {
        fb_reset_parser();
        g_cx = 0;
        g_cy++;
        if (g_cy >= g_rows) {
            fb_scroll_one_row();
            g_cy = g_rows - 1U;
        }
        return;
    }

    if (g_ansi_state == ANSI_ESC) {
        fb_handle_esc(c);
        return;
    }

    if (g_ansi_state == ANSI_CSI) {
        if (c == '?' && !g_ansi_param_started && g_ansi_param_count == 0) {
            g_ansi_private = true;
            return;
        }
        if (c >= '0' && c <= '9') {
            if (g_ansi_param_count == 0) {
                g_ansi_param_count = 1;
            }
            if (g_ansi_param_count <= ANSI_MAX_PARAMS) {
                size_t idx = g_ansi_param_count - 1U;
                g_ansi_params[idx] = (g_ansi_params[idx] * 10) + (c - '0');
                g_ansi_param_started = true;
            }
            return;
        }
        if (c == ';') {
            g_ansi_param_started = true;
            if (g_ansi_param_count == 0) {
                g_ansi_param_count = 1;
            }
            if (g_ansi_param_count < ANSI_MAX_PARAMS) {
                g_ansi_param_count++;
            }
            return;
        }
        /* Parameter/intermediate bytes 0x20..0x2F */
        if (uc >= 0x20U && uc <= 0x2FU) {
            return;
        }
        /* Final byte 0x40..0x7E */
        if (uc >= 0x40U && uc <= 0x7EU) {
            if (!g_ansi_private) {
                fb_handle_csi(c);
            }
            fb_reset_parser();
            return;
        }
        /* Invalid sequence byte: abort sequence cleanly */
        fb_reset_parser();
        return;
    }

    if (uc == 0x1BU) { /* ESC */
        g_ansi_state = ANSI_ESC;
        return;
    }

    if (uc == '\t') {
        size_t next = (g_cx + 4U) & ~3U;
        g_cx = (next < g_cols) ? next : g_cols;
        if (g_cx >= g_cols) {
            g_cx = 0;
            g_cy++;
            if (g_cy >= g_rows) {
                fb_scroll_one_row();
                g_cy = g_rows - 1U;
            }
        }
        return;
    }

    if (uc == '\b') {
        if (g_cx > 0) {
            g_cx--;
        }
        return;
    }

    if (uc == '\f') {
        fb_clear_screen_and_home();
        return;
    }

    if (g_cx >= g_cols) {
        g_cx = 0;
        g_cy++;
        if (g_cy >= g_rows) {
            fb_scroll_one_row();
            g_cy = g_rows - 1U;
        }
    }

    fb_draw_glyph(g_cx, g_cy, uc);
    g_cx++;
}

static size_t fb_tty_write(struct tty *t, const char *buf, size_t len)
{
    (void)t;
    if (!g_fb_ready || !buf || len == 0) {
        return 0;
    }

    for (size_t i = 0; i < len; i++) {
        fb_putc_cell(buf[i]);
    }
    return len;
}

static const struct tty_ops g_fb_tty_ops = {
    .write = fb_tty_write,
    .read_char = NULL,
    .on_switch = NULL,
};

static int fb_subsystem_init(void)
{
    struct limine_framebuffer *lfb = fb_get_primary();
    if (!lfb || !lfb->address || lfb->width == 0 || lfb->height == 0) {
        return -2;
    }
    if (lfb->bpp != 32 && lfb->bpp != 24) {
        return -3;
    }

    g_fb.addr = (uint8_t *)lfb->address;
    g_fb.width = lfb->width;
    g_fb.height = lfb->height;
    g_fb.pitch = lfb->pitch;
    g_fb.bpp = lfb->bpp;
    g_fb.red_shift = lfb->red_mask_shift;
    g_fb.green_shift = lfb->green_mask_shift;
    g_fb.blue_shift = lfb->blue_mask_shift;
    g_fb_ready = true;


    fb_init_font(NULL, 0);
    g_cols = (size_t)(g_fb.width / g_font_w);
    g_rows = (size_t)(g_fb.height / g_font_h);
    g_cx = 0;
    g_cy = 0;
    g_fg = fb_pack_color(220, 224, 232);
    g_bg = fb_pack_color(0, 0, 0);

    fb_clear(g_bg);

    if (register_tty_by_name("tty0", &g_fb_tty_ops, &g_fb) != 0) {
        return -4;
    }
    tty_switch_by_name("tty0");

    return 0;
}

DMG_DEFINE_SUBSYSTEM(fb_subsys, "fb", DMG_PRIO_CONSOLE, true, fb_subsystem_init, NULL);