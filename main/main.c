/*
 * Interface do carro (demo com valores simulados)
 * Ecra redondo 800x800, tema escuro. 4 ecras: Inicio, Navegacao, Musica, Motor.
 * Toque: deslizar para os lados muda de ecra; os botoes em favo sao carregaveis.
 * Texto sem acentos (a fonte nao os tem).
 */
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "lvgl.h"
#include "bsp/esp32_p4_wifi6_touch_lcd_xc.h"
#include "bt_link.h"

static const char *TAG = "carui";

/* ---------------- imagens embutidas ---------------- */
extern const uint8_t bg_circuit_start[] asm("_binary_bg_circuit_bin_start");
extern const uint8_t bg_map_start[]     asm("_binary_bg_map_bin_start");
extern const uint8_t map_card_start[]   asm("_binary_map_card_bin_start");
extern const uint8_t hex68_start[]      asm("_binary_hex68_bin_start");
extern const uint8_t hex84_start[]      asm("_binary_hex84_bin_start");
extern const uint8_t hex92_start[]      asm("_binary_hex92_bin_start");
extern const uint8_t turn_right_start[] asm("_binary_turn_right_bin_start");

#define DSC(name, cfmt, W, H, BPP) \
    static const lv_image_dsc_t name##_dsc = { \
        .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = cfmt, .w = W, .h = H, .stride = (W) * (BPP)}, \
        .data_size = (W) * (H) * (BPP), .data = name##_start }

DSC(bg_circuit, LV_COLOR_FORMAT_RGB565, 800, 800, 2);
DSC(bg_map,     LV_COLOR_FORMAT_RGB565, 800, 800, 2);
DSC(map_card,   LV_COLOR_FORMAT_RGB565, 460, 300, 2);
DSC(hex68,      LV_COLOR_FORMAT_ARGB8888, 148, 148, 4);
DSC(hex84,      LV_COLOR_FORMAT_ARGB8888, 180, 180, 4);
DSC(hex92,      LV_COLOR_FORMAT_ARGB8888, 196, 196, 4);
DSC(turn_right, LV_COLOR_FORMAT_ARGB8888, 96, 96, 4);

/* ---------------- cores ---------------- */
#define C_TEXT   lv_color_hex(0xE8ECF4)
#define C_DIM    lv_color_hex(0xAAB3C5)
#define C_GOLD   lv_color_hex(0xE3A33B)
#define C_TEAL   lv_color_hex(0x2DD4A7)
#define C_BLUE   lv_color_hex(0x4C8DFF)
#define C_DARK   lv_color_hex(0x0B0D12)
#define C_RED    lv_color_hex(0x7A2630)

#define NPAGES 4
static lv_obj_t *s_page[NPAGES];
static int s_cur;

/* widgets que a simulacao actualiza */
static lv_obj_t *s_time_lbl, *s_rpm_arc_home, *s_info_lbl, *s_dist_home, *s_dist_nav, *s_eta_lbl;
static lv_obj_t *s_rpm_arc, *s_rpm_lbl, *s_temp_lbl, *s_pedal_lbl;
static lv_obj_t *s_prog_arc, *s_play_icon, *s_play_icon_home;
static bool s_playing = false;
static lv_obj_t *s_title_home, *s_title_lbl, *s_artist_lbl, *s_bt_lbl;

/* ---------------- helpers ---------------- */
static lv_obj_t *mk_page(void)
{
    lv_obj_t *p = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, 800, 800);
    lv_obj_set_pos(p, 0, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    return p;
}

static lv_obj_t *mk_img(lv_obj_t *parent, const lv_image_dsc_t *dsc, int x, int y)
{
    lv_obj_t *im = lv_image_create(parent);
    lv_image_set_src(im, dsc);
    lv_obj_set_pos(im, x, y);
    return im;
}

static lv_obj_t *mk_label(lv_obj_t *parent, const char *txt, const lv_font_t *font,
                          lv_color_t col, int cx, int cy)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, col, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, cx - 400, cy - 400);
    return l;
}

/* etiqueta alinhada a esquerda a partir de (x, cy) */
static lv_obj_t *mk_label_left(lv_obj_t *parent, const char *txt, const lv_font_t *font,
                               lv_color_t col, int x, int cy)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, col, 0);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, x, cy - 400);
    return l;
}

static lv_obj_t *mk_pill(lv_obj_t *parent, int x, int y, int w, int h, int opa, bool gold)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_style_radius(o, h / 2 > 48 ? 48 : h / 2, 0);
    lv_obj_set_style_bg_color(o, C_DARK, 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    if (gold) {
        lv_obj_set_style_border_color(o, C_GOLD, 0);
        lv_obj_set_style_border_opa(o, LV_OPA_80, 0);
        lv_obj_set_style_border_width(o, 4, 0);
    }
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void hex_cb(lv_event_t *e);

/* ---------------- aviso de chamada (por cima de todas as paginas) ---------------- */
static lv_obj_t *s_call_ov, *s_call_title, *s_call_num, *s_call_answer, *s_call_end;

static void answer_cb(lv_event_t *e) { (void)e; bt_link_cmd(6); }
static void reject_cb(lv_event_t *e) { (void)e; bt_link_cmd(5); }

static lv_obj_t *mk_round_btn(lv_obj_t *parent, int d, int cx, int cy, lv_color_t bg,
                              int rot10, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, d, d);
    lv_obj_set_pos(b, cx - d / 2, cy - d / 2);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(b, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, LV_SYMBOL_CALL);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_center(l);
    if (rot10) {
        lv_obj_set_style_transform_pivot_x(l, LV_PCT(50), 0);
        lv_obj_set_style_transform_pivot_y(l, LV_PCT(50), 0);
        lv_obj_set_style_transform_rotation(l, rot10, 0);
    }
    return b;
}

static void build_call_overlay(void)
{
    s_call_ov = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_call_ov);
    lv_obj_set_size(s_call_ov, 800, 800);
    lv_obj_set_pos(s_call_ov, 0, 0);
    lv_obj_set_style_bg_color(s_call_ov, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_call_ov, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_call_ov, LV_OBJ_FLAG_CLICKABLE);       /* apanha toques */
    lv_obj_remove_flag(s_call_ov, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_call_ov, LV_OBJ_FLAG_HIDDEN);

    s_call_title = mk_label(s_call_ov, "Chamada a receber", &lv_font_montserrat_32, lv_color_white(), 400, 120);

    /* avatar: anel branco com cabeca e ombros */
    lv_obj_t *ring = lv_obj_create(s_call_ov);
    lv_obj_remove_style_all(ring);
    lv_obj_set_size(ring, 230, 230);
    lv_obj_set_pos(ring, 285, 190);
    lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(ring, lv_color_white(), 0);
    lv_obj_set_style_border_width(ring, 8, 0);
    lv_obj_set_style_clip_corner(ring, true, 0);
    lv_obj_remove_flag(ring, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *head = lv_obj_create(ring);
    lv_obj_remove_style_all(head);
    lv_obj_set_size(head, 76, 76);
    lv_obj_set_pos(head, 67, 40);
    lv_obj_set_style_radius(head, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(head, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(head, LV_OPA_COVER, 0);
    lv_obj_t *body = lv_obj_create(ring);
    lv_obj_remove_style_all(body);
    lv_obj_set_size(body, 160, 160);
    lv_obj_set_pos(body, 42, 130);
    lv_obj_set_style_radius(body, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(body, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);

    s_call_num = mk_label(s_call_ov, "", &lv_font_montserrat_48, lv_color_white(), 400, 500);

    s_call_answer = mk_round_btn(s_call_ov, 130, 270, 650, lv_color_hex(0x2BE60F), 0, answer_cb);
    s_call_end    = mk_round_btn(s_call_ov, 130, 530, 650, lv_color_hex(0xD40000), 1350, reject_cb);
}

static void update_call_overlay(const bt_info_t *bi)
{
    if (bi->call == 0 || !bi->link_ok) {
        lv_obj_add_flag(s_call_ov, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    const char *t = bi->call == 1 ? "Chamada a receber" : (bi->call == 2 ? "Em chamada" : "A chamar...");
    lv_label_set_text(s_call_title, t);
    lv_label_set_text(s_call_num, bi->number[0] ? bi->number : (bi->call == 1 ? "Numero desconhecido" : ""));
    if (bi->call == 1) {
        lv_obj_remove_flag(s_call_answer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(s_call_end, 530 - 65, 650 - 65);
    } else {
        lv_obj_add_flag(s_call_answer, LV_OBJ_FLAG_HIDDEN);      /* so desligar */
        lv_obj_set_pos(s_call_end, 400 - 65, 650 - 65);
    }
    lv_obj_remove_flag(s_call_ov, LV_OBJ_FLAG_HIDDEN);
}

/* botao em favo, centrado em (cx,cy), com simbolo (texto LV_SYMBOL_*) */
static lv_obj_t *mk_hex(lv_obj_t *parent, const lv_image_dsc_t *dsc, int cx, int cy,
                        const char *symbol, lv_color_t col, const lv_font_t *font, int id)
{
    lv_obj_t *im = lv_image_create(parent);
    lv_image_set_src(im, dsc);
    lv_obj_set_pos(im, cx - dsc->header.w / 2, cy - dsc->header.h / 2);
    lv_obj_add_flag(im, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_opa(im, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_add_event_cb(im, hex_cb, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    lv_obj_t *l = lv_label_create(im);
    lv_label_set_text(l, symbol);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, col, 0);
    lv_obj_center(l);
    return l;
}

static lv_obj_t *mk_arc(lv_obj_t *parent, int diam, int width, int start, int end)
{
    lv_obj_t *a = lv_arc_create(parent);
    lv_obj_set_size(a, diam, diam);
    lv_obj_center(a);
    lv_obj_remove_style(a, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_rotation(a, 0);
    lv_arc_set_bg_angles(a, start, end);
    lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_INDICATOR);
    return a;
}

/* ---------------- navegacao entre ecras ---------------- */
static void show_page(int idx)
{
    s_cur = (idx + NPAGES) % NPAGES;
    for (int i = 0; i < NPAGES; i++) {
        if (i == s_cur) lv_obj_remove_flag(s_page[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_page[i], LV_OBJ_FLAG_HIDDEN);
    }
}

/* Deslize: le o toque diretamente do dispositivo de entrada (nao depende dos objetos) */
static void swipe_poll(lv_timer_t *t)
{
    (void)t;
    static bool down;
    static lv_point_t start, last;
    lv_indev_t *in = NULL;
    while ((in = lv_indev_get_next(in)) != NULL) {
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER) break;
    }
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    bool pr = (lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED);
    if (pr && !down) { start = p; down = true; }
    if (pr) last = p;
    if (!pr && down) {
        down = false;
        int dx = last.x - start.x, dy = last.y - start.y;
        ESP_LOGI(TAG, "toque dx=%d dy=%d", dx, dy);
        if (abs(dx) > 80 && abs(dx) > abs(dy) * 3 / 2) {
            show_page(dx < 0 ? s_cur + 1 : s_cur - 1);
        }
    }
}

/* tira o "clicavel" a tudo menos aos botoes em favo, para o deslize chegar ao ecra */
static void make_swipeable(lv_obj_t *o)
{
    uint32_t n = lv_obj_get_child_count(o);
    for (uint32_t k = 0; k < n; k++) {
        lv_obj_t *c = lv_obj_get_child(o, k);
        if (lv_obj_get_event_count(c) == 0) {
            lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
        }
        make_swipeable(c);
    }
}

static void hex_cb(lv_event_t *e)
{
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    if (id == 2 || id == 4) { /* play / pausa */
        s_playing = !s_playing;
        const char *sym = s_playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY;
        lv_label_set_text(s_play_icon, sym);
        lv_label_set_text(s_play_icon_home, sym);
        bt_link_cmd(s_playing ? 1 : 2);
    } else if (id == 3) {
        bt_link_cmd(3);
    } else if (id == 1) {
        bt_link_cmd(4);
    }
}

/* ---------------- ecra 1: inicio ---------------- */
static void build_home(lv_obj_t *p)
{
    mk_img(p, &bg_circuit_dsc, 0, 0);

    lv_obj_t *track = mk_arc(p, 760, 20, 135, 45);
    lv_obj_set_style_arc_color(track, C_DARK, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(track, LV_OPA_60, LV_PART_MAIN);
    lv_obj_set_style_arc_color(track, C_TEAL, LV_PART_INDICATOR);
    lv_arc_set_range(track, 0, 6000);
    lv_arc_set_value(track, 2150);
    s_rpm_arc_home = track;

    s_time_lbl = mk_label(p, "21:34", &lv_font_montserrat_40, C_TEXT, 390, 124);
    lv_obj_t *dot = lv_obj_create(p);
    lv_obj_remove_style_all(dot);
    lv_obj_set_size(dot, 14, 14);
    lv_obj_set_pos(dot, 528, 118);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, C_BLUE, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);

    /* cartao do mapa */
    lv_obj_t *card = lv_obj_create(p);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 460, 300);
    lv_obj_set_pos(card, 170, 184);
    lv_obj_set_style_radius(card, 44, 0);
    lv_obj_set_style_clip_corner(card, true, 0);
    lv_obj_set_style_border_color(card, C_GOLD, 0);
    lv_obj_set_style_border_opa(card, LV_OPA_80, 0);
    lv_obj_set_style_border_width(card, 4, 0);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    mk_img(card, &map_card_dsc, 0, 0);
    mk_pill(card, 16, 16, 210, 68, LV_OPA_90, false);
    lv_obj_t *ar = mk_img(card, &turn_right_dsc, 22, 20);
    lv_image_set_scale(ar, 160);
    s_dist_home = lv_label_create(card);
    lv_label_set_text(s_dist_home, "300 m");
    lv_obj_set_style_text_font(s_dist_home, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(s_dist_home, lv_color_white(), 0);
    lv_obj_set_pos(s_dist_home, 96, 28);

    mk_label(p, "Av. da Liberdade", &lv_font_montserrat_22, C_DIM, 400, 530);

    /* musica */
    mk_pill(p, 180, 566, 400, 88, LV_OPA_80, false);
    s_title_home = mk_label_left(p, "Sem telemovel", &lv_font_montserrat_26, C_TEXT, 216, 610);
    lv_obj_set_width(s_title_home, 330);
    lv_label_set_long_mode(s_title_home, LV_LABEL_LONG_DOT);
    s_play_icon_home = mk_hex(p, &hex68_dsc, 600, 610, LV_SYMBOL_PLAY, C_GOLD, &lv_font_montserrat_32, 4);

    s_info_lbl = mk_label(p, "82 C  |  2150 rpm", &lv_font_montserrat_22, C_DIM, 400, 724);
}

/* ---------------- ecra 2: navegacao ---------------- */
static void build_nav(lv_obj_t *p)
{
    mk_img(p, &bg_map_dsc, 0, 0);

    mk_pill(p, 150, 84, 500, 164, LV_OPA_90, true);
    mk_img(p, &turn_right_dsc, 180, 118);
    s_dist_nav = lv_label_create(p);
    lv_label_set_text(s_dist_nav, "300 m");
    lv_obj_set_style_text_font(s_dist_nav, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_dist_nav, lv_color_white(), 0);
    lv_obj_set_pos(s_dist_nav, 316, 108);
    lv_obj_t *st = lv_label_create(p);
    lv_label_set_text(st, "Av. da Liberdade");
    lv_obj_set_style_text_font(st, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(st, C_DIM, 0);
    lv_obj_set_pos(st, 316, 176);

    mk_pill(p, 216, 676, 368, 72, LV_OPA_90, false);
    s_eta_lbl = mk_label(p, "14:12  |  8,4 km  |  12 min", &lv_font_montserrat_22, C_TEAL, 400, 712);
}

/* ---------------- ecra 3: musica ---------------- */
static void build_music(lv_obj_t *p)
{
    mk_img(p, &bg_circuit_dsc, 0, 0);

    lv_obj_t *ring = mk_arc(p, 754, 14, 0, 360);
    lv_arc_set_rotation(ring, 270);
    lv_obj_set_style_arc_color(ring, C_DARK, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(ring, LV_OPA_60, LV_PART_MAIN);
    lv_obj_set_style_arc_color(ring, C_BLUE, LV_PART_INDICATOR);
    lv_arc_set_range(ring, 0, 100);
    lv_arc_set_value(ring, 0);
    s_prog_arc = ring;

    lv_obj_t *cover = lv_obj_create(p);
    lv_obj_remove_style_all(cover);
    lv_obj_set_size(cover, 248, 248);
    lv_obj_set_pos(cover, 276, 126);
    lv_obj_set_style_radius(cover, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(cover, C_DARK, 0);
    lv_obj_set_style_bg_opa(cover, LV_OPA_70, 0);
    lv_obj_set_style_border_color(cover, C_GOLD, 0);
    lv_obj_set_style_border_width(cover, 5, 0);
    lv_obj_remove_flag(cover, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *note = lv_label_create(cover);
    lv_label_set_text(note, LV_SYMBOL_AUDIO);
    lv_obj_set_style_text_font(note, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(note, C_DIM, 0);
    lv_obj_center(note);

    s_title_lbl = mk_label(p, "Sem telemovel", &lv_font_montserrat_32, lv_color_white(), 400, 430);
    lv_obj_set_width(s_title_lbl, 520);
    lv_obj_set_style_text_align(s_title_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_title_lbl, LV_LABEL_LONG_DOT);
    s_artist_lbl = mk_label(p, "Bluetooth: BMW E39", &lv_font_montserrat_22, C_DIM, 400, 476);
    lv_obj_set_width(s_artist_lbl, 520);
    lv_obj_set_style_text_align(s_artist_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_artist_lbl, LV_LABEL_LONG_DOT);
    s_bt_lbl = mk_label(p, "BT: a ligar...", &lv_font_montserrat_16, C_DIM, 400, 508);

    mk_hex(p, &hex68_dsc, 224, 636, LV_SYMBOL_PREV, C_TEXT, &lv_font_montserrat_32, 1);
    s_play_icon = mk_hex(p, &hex84_dsc, 400, 636, LV_SYMBOL_PLAY, C_GOLD, &lv_font_montserrat_40, 2);
    mk_hex(p, &hex68_dsc, 576, 636, LV_SYMBOL_NEXT, C_TEXT, &lv_font_montserrat_32, 3);
}

/* ---------------- ecra 4: motor ---------------- */
static void build_engine(lv_obj_t *p)
{
    mk_img(p, &bg_circuit_dsc, 0, 0);

    lv_obj_t *track = mk_arc(p, 700, 36, 135, 45);
    lv_obj_set_style_arc_color(track, C_DARK, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(track, LV_OPA_60, LV_PART_MAIN);
    lv_obj_set_style_arc_width(track, 0, LV_PART_INDICATOR);

    lv_obj_t *red = mk_arc(p, 700, 36, 338, 45);
    lv_obj_set_style_arc_color(red, C_RED, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(red, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_width(red, 0, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(red, false, LV_PART_MAIN);

    s_rpm_arc = mk_arc(p, 700, 36, 135, 45);
    lv_obj_set_style_arc_opa(s_rpm_arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_rpm_arc, C_TEAL, LV_PART_INDICATOR);
    lv_arc_set_range(s_rpm_arc, 0, 6000);
    lv_arc_set_value(s_rpm_arc, 2150);

    mk_label(p, "MOTOR", &lv_font_montserrat_22, C_DIM, 400, 216);
    s_rpm_lbl = mk_label(p, "2150", &lv_font_montserrat_48, lv_color_white(), 400, 424);
    mk_label(p, "rpm", &lv_font_montserrat_22, C_DIM, 400, 490);

    mk_hex(p, &hex92_dsc, 280, 624, "", C_TEXT, &lv_font_montserrat_16, 5);
    mk_hex(p, &hex92_dsc, 524, 624, "", C_TEXT, &lv_font_montserrat_16, 6);
    s_temp_lbl = mk_label(p, "82 C", &lv_font_montserrat_26, lv_color_white(), 280, 618);
    mk_label(p, "agua", &lv_font_montserrat_16, C_DIM, 280, 654);
    s_pedal_lbl = mk_label(p, "24 %", &lv_font_montserrat_26, lv_color_white(), 524, 618);
    mk_label(p, "pedal", &lv_font_montserrat_16, C_DIM, 524, 654);
}

/* ---------------- simulacao (valores falsos para testar o ecra) ---------------- */
static void sim_cb(lv_timer_t *t)
{
    static uint32_t tick;
    tick++;
    float ph = tick * 0.05f;
    int rpm = (int)(900 + 2600 * (0.5f + 0.5f * sinf(ph)));
    int temp = 70 + (int)(20 * (1.0f - expf(-(float)tick / 400.0f)));
    int pedal = (int)(100 * (0.5f + 0.5f * sinf(ph - 0.6f)) * 0.6f);
    int dist = 300 - (int)((tick / 4) % 300);
    int secs = 34 * 60 + (int)(tick / 10);
    char b[48];

    lv_arc_set_value(s_rpm_arc_home, rpm);
    lv_arc_set_value(s_rpm_arc, rpm);
    snprintf(b, sizeof(b), "%d", rpm);
    lv_label_set_text(s_rpm_lbl, b);
    snprintf(b, sizeof(b), "%d C", temp);
    lv_label_set_text(s_temp_lbl, b);
    snprintf(b, sizeof(b), "%d %%", pedal);
    lv_label_set_text(s_pedal_lbl, b);
    snprintf(b, sizeof(b), "%d C  |  %d rpm", temp, rpm);
    lv_label_set_text(s_info_lbl, b);
    snprintf(b, sizeof(b), "%d m", dist);
    lv_label_set_text(s_dist_home, b);
    lv_label_set_text(s_dist_nav, b);
    snprintf(b, sizeof(b), "21:%02d", (secs / 60) % 60);
    lv_label_set_text(s_time_lbl, b);

    /* musica real vinda do ESP32 Bluetooth */
    static uint32_t last_rev = 0xFFFFFFFF, last_prev = 0xFFFFFFFF;
    static int last_state = -1;
    bt_info_t bi;
    bt_link_get(&bi);
    update_call_overlay(&bi);
    int state = !bi.link_ok ? 0 : (!bi.conn ? 1 : 2);
    if (bi.rev != last_rev || state != last_state) {
        const char *t = bi.title, *a = bi.artist;
        if (state == 0) { t = "Sem ESP32 BT"; a = "ver cabo UART"; }
        else if (state == 1) { t = "Liga o telemovel"; a = "Bluetooth: BMW E39"; }
        else if (!t[0]) { t = "Telemovel ligado"; a = "Abre o Spotify"; }
        lv_label_set_text(s_title_home, t);
        lv_label_set_text(s_title_lbl, t);
        lv_label_set_text(s_artist_lbl, a);
        last_rev = bi.rev;
    }
    if (state != last_state) {
        lv_label_set_text(s_bt_lbl, state == 0 ? "BT: sem ligacao ao modulo" :
                                    state == 1 ? "BT: a espera do telemovel" : "BT: ligado");
        last_state = state;
    }
    if (bi.play_rev != last_prev) {
        s_playing = (bi.play == 1);
        const char *sym = s_playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY;
        lv_label_set_text(s_play_icon, sym);
        lv_label_set_text(s_play_icon_home, sym);
        last_prev = bi.play_rev;
    }
    if (bi.len_ms > 0) {
        int pc = (int)((uint64_t)bi.pos_ms * 100 / bi.len_ms);
        lv_arc_set_value(s_prog_arc, pc > 100 ? 100 : pc);
    } else {
        lv_arc_set_value(s_prog_arc, 0);
    }
}

void app_main(void)
{
    bsp_display_cfg_t cfg = {
        .lv_adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG(),
        .rotation = ESP_LV_ADAPTER_ROTATE_0,
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL,
        .touch_flags = {.swap_xy = 0, .mirror_x = 0, .mirror_y = 0},
    };
    bsp_display_start_with_config(&cfg);
    bsp_display_backlight_on();

    bsp_display_lock(-1);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);

    for (int i = 0; i < NPAGES; i++) {
        s_page[i] = mk_page();
    }
    build_home(s_page[0]);
    build_nav(s_page[1]);
    build_music(s_page[2]);
    build_engine(s_page[3]);
    for (int i = 0; i < NPAGES; i++) make_swipeable(s_page[i]);
    show_page(0);
    build_call_overlay();

    lv_timer_create(sim_cb, 100, NULL);
    lv_timer_create(swipe_poll, 15, NULL);
    bsp_display_unlock();
    bt_link_start();
    ESP_LOGI(TAG, "interface pronta");
}
