/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "ui.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "bsp/display.h"
#include "pax_fonts.h"
#include "pax_gfx.h"
#include "pax_text.h"

#define COL_BG      0xFF080E16
#define COL_PANEL   0xFF0E1824
#define COL_FRAME   0xFF23405E
#define COL_TXT     0xFFD8E6F2
#define COL_DIM     0xFF748CA4
#define COL_ACCENT  0xFF66D9FF
#define COL_GOOD    0xFF62F08A
#define COL_WARN    0xFFFFC050
#define COL_BAD     0xFFFF5F55
#define COL_SEL     0xFF173A5E

static pax_buf_t fb;
static bool s_up;
static int s_w = 800, s_h = 480;

bool ui_init(void)
{
    size_t h_res = 0, v_res = 0;
    bsp_display_color_format_t fmt = BSP_DISPLAY_COLOR_FORMAT_24_888RGB;
    bsp_display_endianness_t end = BSP_DISPLAY_ENDIAN_LITTLE;
    if (bsp_display_get_parameters(&h_res, &v_res, &fmt, &end) != ESP_OK) return false;
    s_w = (int)h_res;
    s_h = (int)v_res;
    pax_buf_type_t pfmt = PAX_BUF_24_888RGB;
    if (fmt == BSP_DISPLAY_COLOR_FORMAT_16_565RGB) pfmt = PAX_BUF_16_565RGB;
    else if (fmt == BSP_DISPLAY_COLOR_FORMAT_32_8888ARGB) pfmt = PAX_BUF_32_8888ARGB;
    bsp_display_rotation_t rot = bsp_display_get_default_rotation();
    pax_orientation_t o = PAX_O_UPRIGHT;
    if (rot == BSP_DISPLAY_ROTATION_90) o = PAX_O_ROT_CCW;
    else if (rot == BSP_DISPLAY_ROTATION_180) o = PAX_O_ROT_HALF;
    else if (rot == BSP_DISPLAY_ROTATION_270) o = PAX_O_ROT_CW;
    pax_buf_init(&fb, NULL, s_w, s_h, pfmt);
    pax_buf_reversed(&fb, end == BSP_DISPLAY_ENDIAN_BIG);
    pax_buf_set_orientation(&fb, o);
    s_up = true;
    return true;
}

static void present(void)
{
    if (s_up) bsp_display_blit(0, 0, s_w, s_h, pax_buf_get_pixels(&fb));
}
static void rect(int x, int y, int w, int h, uint32_t col) { pax_simple_rect(&fb, col, (float)x, (float)y, (float)w, (float)h); }
static void frame(int x, int y, int w, int h, uint32_t col)
{
    rect(x, y, w, 1, col);
    rect(x, y + h - 1, w, 1, col);
    rect(x, y, 1, h, col);
    rect(x + w - 1, y, 1, h, col);
}
static void text(int x, int y, float size, uint32_t col, const char *s)
{
    pax_draw_text(&fb, col, pax_font_sky_mono, size, (float)x, (float)y, s);
}
static void text_clip(int x, int y, float size, uint32_t col, int maxw, const char *s)
{
    char b[200];
    snprintf(b, sizeof b, "%s", s);
    size_t n = strlen(b);
    while (n > 0) {
        pax_vec2f sz = pax_text_size(pax_font_sky_mono, size, b);
        if (sz.x <= (float)maxw) break;
        b[--n] = 0;
    }
    text(x, y, size, col, b);
}
static void fmt(char *out, size_t cap, const char *f, ...)
{
    va_list ap;
    va_start(ap, f);
    vsnprintf(out, cap, f, ap);
    va_end(ap);
}

static uint32_t net_colour(enum net_state st)
{
    switch (st) {
    case NET_CONNECTED: return COL_GOOD;
    case NET_CONNECTING: return COL_WARN;
    case NET_NO_RADIO: return COL_BAD;
    case NET_NO_WIFI: return COL_WARN;
    case NET_ERROR: return COL_BAD;
    default: return COL_DIM;
    }
}

void ui_draw_manager(const struct c6_image *imgs, int n, int sel, bool sd_ok, const char *sd_err)
{
    if (!s_up) return;
    pax_background(&fb, COL_BG);
    rect(0, 0, s_w, 34, 0xFF0C1E30);
    text(8, 5, 20, COL_ACCENT, "C6 FIRMWARE MANAGER");
    text_clip(356, 8, 14, net_colour(net_state_get()), 286, net_status_text());
    char b[160];
    fmt(b, sizeof b, "SD: %s", sd_ok ? "OK" : (sd_err ? sd_err : "no"));
    text_clip(646, 8, 14, sd_ok ? COL_GOOD : COL_BAD, 148, b);

    /* left: images */
    frame(4, 38, 520, 408, COL_FRAME);
    rect(5, 39, 518, 22, COL_PANEL);
    text(10, 42, 14, COL_ACCENT, "IMAGENES EN /sd/c6-fw");
    fmt(b, sizeof b, "%d", n);
    text(480, 43, 13, COL_DIM, b);
    if (!sd_ok) {
        text_clip(14, 80, 15, COL_BAD, 500, sd_err ? sd_err : "SD no disponible");
        text_clip(14, 112, 13, COL_DIM, 500, "Inserta una SD FAT32 y pulsa R para reintentar.");
    } else if (n == 0) {
        text_clip(14, 80, 15, COL_DIM, 500, "No hay imagenes .zz/.bin en /sd/c6-fw");
        text_clip(14, 112, 13, COL_DIM, 500, "Pulsa P para descargar una version del repositorio.");
    }
    const int rows = 13;
    const int first = sel >= rows ? sel - rows + 1 : 0;
    for (int i = 0; i < rows && first + i < n; i++) {
        const int idx = first + i;
        const struct c6_image *im = &imgs[idx];
        const int y = 66 + i * 28;
        if (idx == sel) rect(6, y - 2, 516, 26, COL_SEL);
        text_clip(10, y, 14, idx == sel ? COL_ACCENT : COL_TXT, 300, im->name);
        text(320, y + 1, 12, COL_DIM, im->version);
        fmt(b, sizeof b, "%luK %s", (unsigned long)((im->size + 1023) / 1024), im->zlib ? "ZZ" : "BIN");
        text(420, y + 1, 12, im->zlib ? COL_GOOD : COL_WARN, b);
    }
    text_clip(10, 428, 11, COL_DIM, 508, "Selecciona una imagen y pulsa ENTER para flashearla al C6.");

    /* right: details + help */
    frame(528, 38, 268, 408, COL_FRAME);
    rect(529, 39, 266, 22, COL_PANEL);
    text(534, 42, 14, COL_ACCENT, "DETALLE");
    if (n > 0 && sel >= 0 && sel < n) {
        const struct c6_image *im = &imgs[sel];
        int y = 70;
        fmt(b, sizeof b, "Archivo: %s", im->file);
        text_clip(534, y, 12, COL_TXT, 256, b); y += 24;
        fmt(b, sizeof b, "Nombre: %s", im->name);
        text_clip(534, y, 12, COL_TXT, 256, b); y += 24;
        fmt(b, sizeof b, "Version: %s", im->version);
        text_clip(534, y, 12, COL_TXT, 256, b); y += 24;
        fmt(b, sizeof b, "Origen: %s", im->source[0] ? im->source : "-");
        text_clip(534, y, 12, COL_DIM, 256, b); y += 24;
        fmt(b, sizeof b, "En SD: %lu KB", (unsigned long)((im->size + 1023) / 1024));
        text(534, y, 12, COL_TXT, b); y += 20;
        if (im->zlib) {
            fmt(b, sizeof b, "Sin comprimir: %lu KB", (unsigned long)((im->usize + 1023) / 1024));
            text(534, y, 12, im->usize ? COL_TXT : COL_BAD, b);
            y += 20;
            if (!im->usize) text_clip(534, y, 11, COL_BAD, 256, "Falta usize en el sidecar .json");
            y += 16;
        }
        y += 14;
        text(534, y, 12, COL_ACCENT, "ENTER  flashear al C6"); y += 20;
        text(534, y, 12, COL_ACCENT, "F4     borrar imagen"); y += 20;
    }
    int y = 330;
    text(534, y, 12, COL_GOOD, "P  descargar release"); y += 20;
    text(534, y, 12, COL_DIM, "   (GitHub tanmatsu-radio)"); y += 20;
    text(534, y, 12, COL_TXT, "W  reintentar WiFi"); y += 20;
    text(534, y, 12, COL_TXT, "R  recargar SD"); y += 20;
    text(534, y, 12, COL_TXT, "F1 salir al launcher");

    rect(0, 450, s_w, 30, 0xFF0C1E30);
    text(6, 456, 13, COL_DIM, "El P4 no se toca; se reemplaza el firmware del ESP32-C6.");
    present();
}

void ui_draw_picker(const char *title, const char *subtitle, char tags[][16], int n, int sel)
{
    if (!s_up) return;
    pax_background(&fb, COL_BG);
    rect(0, 0, s_w, 56, 0xFF0C1E30);
    text(16, 12, 24, COL_ACCENT, title);
    if (subtitle) text_clip(20, 66, 14, COL_DIM, 760, subtitle);
    frame(30, 96, 740, 330, COL_FRAME);
    rect(31, 97, 738, 328, COL_PANEL);
    const int rows = 10;
    const int first = sel >= rows ? sel - rows + 1 : 0;
    for (int i = 0; i < rows && first + i < n; i++) {
        const int idx = first + i;
        const int y = 110 + i * 30;
        if (idx == sel) rect(36, y - 3, 728, 28, COL_SEL);
        text(48, y, 16, idx == sel ? COL_ACCENT : COL_TXT, tags[idx]);
    }
    text(36, 438, 14, COL_WARN, "UP/DOWN elegir   RETURN descargar   ESC cancelar");
    present();
}

void ui_draw_message(const char *title, const char *l1, const char *l2, const char *l3, const char *keys)
{
    if (!s_up) return;
    pax_background(&fb, COL_BG);
    rect(0, 0, s_w, 56, 0xFF0C1E30);
    text(16, 12, 24, COL_ACCENT, title);
    if (l1) text_clip(28, 110, 17, COL_TXT, 740, l1);
    if (l2) text_clip(28, 148, 15, COL_DIM, 740, l2);
    if (l3) text_clip(28, 182, 15, COL_DIM, 740, l3);
    frame(24, 360, 752, 70, COL_FRAME);
    rect(25, 361, 750, 68, COL_PANEL);
    if (keys) text_clip(36, 382, 15, COL_WARN, 730, keys);
    present();
}

void ui_draw_progress(const char *title, const char *msg, int pct)
{
    if (!s_up) return;
    pax_background(&fb, COL_BG);
    rect(0, 0, s_w, 56, 0xFF0C1E30);
    text(16, 12, 24, COL_ACCENT, title);
    text_clip(28, 150, 17, COL_TXT, 740, msg ? msg : "");
    const int bx = 60, by = 240, bw = 680, bh = 36;
    frame(bx, by, bw, bh, COL_FRAME);
    if (pct > 0) rect(bx + 3, by + 3, (bw - 6) * (pct > 100 ? 100 : pct) / 100, bh - 6, COL_GOOD);
    char b[32];
    snprintf(b, sizeof b, "%d%%", pct);
    text(bx + bw + 12, by + 6, 20, COL_TXT, b);
    text(60, 320, 14, COL_DIM, "No desconectes el Tanmatsu.");
    present();
}
