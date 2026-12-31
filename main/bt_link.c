/* Ligacao ao ESP32 Bluetooth: recebe som + metadados por UART e toca no ES8311. */
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/ringbuf.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "bsp/esp32_p4_wifi6_touch_lcd_xc.h"
#include "esp_codec_dev.h"
#include "bt_link.h"
#include "btproto.h"

#define LINK_UART   UART_NUM_1
#define LINK_TX_PIN 37   /* pino TXD do conector -> ESP32 RX2 (GPIO16) */
#define LINK_RX_PIN 52   /* P4 RX <- ESP32 TX2 (GPIO17) */
#define VOLUME      60
#define VOICE_VOL   75
#define VOICE_RATE  16000          /* altifalante e microfones partilham o relogio I2S: 16 kHz nos dois */
#define CALL_MIC    1              /* 0 = so ouvir a chamada (sem microfones) */

static const char *TAG = "bt_link";

static bt_info_t s_info;
static SemaphoreHandle_t s_mtx;
static volatile int64_t s_last_rx_us;
static volatile uint32_t s_rate = 44100;
static volatile uint8_t s_ch = 2;
static RingbufHandle_t s_audio_rb;
static RingbufHandle_t s_voice_rb;               /* voz da chamada (8 kHz mono) vinda do telemovel */
static volatile bool s_voice_active;             /* o altifalante esta a ser usado pela chamada */
static volatile int64_t s_voice_last_rx_us;
static SemaphoreHandle_t s_spk_mtx;
#define AUDIO_RB_SIZE   (64 * 1024)
#define PREFETCH_BYTES  (24 * 1024)
#define DROP_ABOVE      (52 * 1024)

/* UTF-8 -> ASCII (as fontes do ecra nao tem acentos) */
static void to_ascii(const uint8_t *in, int n, char *out, int outsz)
{
    int o = 0;
    for (int i = 0; i < n && o < outsz - 1; i++) {
        uint8_t c = in[i];
        if (c >= 32 && c < 127) { out[o++] = c; continue; }
        if (c == 0xC3 && i + 1 < n) {
            uint8_t d = in[++i];
            static const char *m = "AAAAAAACEEEEIIIIDNOOOOO*OUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
            if (d >= 0x80 && d <= 0xBF) { char r = m[d - 0x80]; if (r != '*' && r != '/') out[o++] = r; else out[o++] = 'o'; }
            continue;
        }
        if (c == 0xE2 && i + 2 < n) { i += 2; out[o++] = '\''; continue; } /* aspas/travessoes */
        if (c >= 0xC0) { while (i + 1 < n && (in[i + 1] & 0xC0) == 0x80) i++; out[o++] = '?'; }
    }
    out[o] = 0;
}

static void handle_frame(uint8_t type, const uint8_t *p, uint16_t len)
{
    s_last_rx_us = esp_timer_get_time();
    switch (type) {
    case BT_T_AUDIO:
        if (xRingbufferSend(s_audio_rb, p, len, 0) != pdTRUE) { /* cheio: deita fora */ }
        break;
    case BT_T_SCO:
        if (s_voice_rb) { xRingbufferSend(s_voice_rb, p, len, 0); s_voice_last_rx_us = esp_timer_get_time(); }
        break;
    case BT_T_META:
        if (len >= 1) {
            xSemaphoreTake(s_mtx, portMAX_DELAY);
            char tmp[128];
            to_ascii(p + 1, len - 1, tmp, sizeof(tmp));
            switch (p[0]) {
            case 1:
                if (strcmp(tmp, s_info.title)) { s_info.pos_ms = 0; s_info.len_ms = 0; }
                strlcpy(s_info.title, tmp, sizeof(s_info.title)); s_info.rev++; break;
            case 2: strlcpy(s_info.artist, tmp, sizeof(s_info.artist)); s_info.rev++; break;
            case 3: strlcpy(s_info.album, tmp, sizeof(s_info.album)); break;
            case 4: s_info.len_ms = (uint32_t)atoi(tmp); break;
            }
            xSemaphoreGive(s_mtx);
        }
        break;
    case BT_T_STATE:
        if (len >= 7) {
            xSemaphoreTake(s_mtx, portMAX_DELAY);
            if (s_info.play != p[1]) s_info.play_rev++;
            if (s_info.conn && !p[0]) { s_info.title[0] = s_info.artist[0] = s_info.album[0] = 0; s_info.rev++; s_info.pos_ms = s_info.len_ms = 0; }
            s_info.conn = p[0]; s_info.play = p[1];
            uint32_t r = p[2] | (p[3] << 8) | (p[4] << 16) | ((uint32_t)p[5] << 24);
            if (r >= 8000 && r <= 96000) s_rate = r;
            if (p[6] == 1 || p[6] == 2) s_ch = p[6];
            xSemaphoreGive(s_mtx);
        }
        break;
    case BT_T_CALL:
        if (len >= 2) {
            xSemaphoreTake(s_mtx, portMAX_DELAY);
            s_info.call = p[0];
            to_ascii(p + 2, len - 2, s_info.number, sizeof(s_info.number));
            xSemaphoreGive(s_mtx);
        }
        break;
    case BT_T_POS:
        if (len >= 4) {
            xSemaphoreTake(s_mtx, portMAX_DELAY);
            s_info.pos_ms = p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
            xSemaphoreGive(s_mtx);
        }
        break;
    }
}

static void rx_task(void *arg)
{
    static uint8_t buf[2048], pl[BT_MAX_PAYLOAD];
    int st = 0; uint8_t type = 0, x = 0; uint16_t len = 0, got = 0;
    for (;;) {
        int n = uart_read_bytes(LINK_UART, buf, sizeof(buf), pdMS_TO_TICKS(20));
        for (int i = 0; i < n; i++) {
            uint8_t c = buf[i];
            switch (st) {
            case 0: st = (c == BT_SYNC0) ? 1 : 0; break;
            case 1: st = (c == BT_SYNC1) ? 2 : (c == BT_SYNC0 ? 1 : 0); break;
            case 2: type = c; x = c; st = 3; break;
            case 3: len = c; x ^= c; st = 4; break;
            case 4: len |= (uint16_t)c << 8; x ^= c; got = 0;
                    st = (len == 0) ? 6 : (len > BT_MAX_PAYLOAD ? 0 : 5); break;
            case 5: pl[got++] = c; x ^= c; if (got == len) st = 6; break;
            case 6: if (c == x) handle_frame(type, pl, len); st = 0; break;
            }
        }
    }
}

/* ---------------- audio ---------------- */
static esp_codec_dev_handle_t s_spk;
static bool s_open;
static uint32_t s_open_rate;

static void spk_close(void)
{
    if (s_open) { esp_codec_dev_close(s_spk); s_open = false; }
}

static bool spk_open(uint32_t rate)
{
    if (!s_spk) s_spk = bsp_audio_codec_speaker_init();
    if (!s_spk) return false;
    esp_codec_dev_sample_info_t fs = { .sample_rate = rate, .channel = 1, .bits_per_sample = 16 };
    esp_codec_dev_set_out_vol(s_spk, VOLUME);
    if (esp_codec_dev_open(s_spk, &fs) != ESP_CODEC_DEV_OK) return false;
    s_open = true; s_open_rate = rate;
    return true;
}

static size_t rb_fill(void)
{
    return AUDIO_RB_SIZE - xRingbufferGetCurFreeSize(s_audio_rb);
}

static void audio_task(void *arg)
{
    static int16_t mono[1024];
    bool prefetch = true;
    int64_t last_data = 0;
    for (;;) {
        size_t fill = rb_fill();
        if (prefetch) {
            if (fill >= PREFETCH_BYTES) prefetch = false;
            else {
                vTaskDelay(pdMS_TO_TICKS(10));
                if (s_open && esp_timer_get_time() - last_data > 1500000) spk_close();
                continue;
            }
        }
        if (fill > DROP_ABOVE) { /* o telemovel e mais rapido que nos: salta um pouco */
            size_t n = 0; void *d = xRingbufferReceiveUpTo(s_audio_rb, &n, 0, 8192);
            if (d) vRingbufferReturnItem(s_audio_rb, d);
        }
        size_t n = 0;
        uint8_t *d = xRingbufferReceiveUpTo(s_audio_rb, &n, pdMS_TO_TICKS(20), 2048);
        if (!d) { prefetch = true; continue; }
        xSemaphoreTake(s_spk_mtx, portMAX_DELAY);
        if (s_voice_active) { xSemaphoreGive(s_spk_mtx); vRingbufferReturnItem(s_audio_rb, d); continue; }
        if (s_open && s_open_rate != s_rate) spk_close();
        if (!s_open && !spk_open(s_rate)) { xSemaphoreGive(s_spk_mtx); vRingbufferReturnItem(s_audio_rb, d); vTaskDelay(pdMS_TO_TICKS(200)); continue; }
        last_data = esp_timer_get_time();
        const int16_t *s = (const int16_t *)d;
        int frames, i;
        if (s_ch == 2) {
            frames = n / 4; if (frames > 1024) frames = 1024;
            for (i = 0; i < frames; i++) mono[i] = (int16_t)(((int)s[2 * i] + s[2 * i + 1]) / 2);
        } else {
            frames = n / 2; if (frames > 1024) frames = 1024;
            for (i = 0; i < frames; i++) mono[i] = s[i];
        }
        esp_codec_dev_write(s_spk, mono, frames * 2);
        xSemaphoreGive(s_spk_mtx);
        vRingbufferReturnItem(s_audio_rb, d);
    }
}

/* ---------------- voz da chamada ---------------- */
static volatile int s_spk_rms;                 /* nivel do que sai no altifalante (para baixar o microfone) */

static void send_frame(uint8_t type, const void *data, uint16_t len)
{
    uint8_t f[8 + 256];
    if (len > 256) return;
    f[0] = BT_SYNC0; f[1] = BT_SYNC1; f[2] = type; f[3] = len & 0xFF; f[4] = len >> 8;
    memcpy(f + 5, data, len);
    uint8_t x = f[2] ^ f[3] ^ f[4];
    for (int i = 0; i < len; i++) x ^= f[5 + i];
    f[5 + len] = x;
    uart_write_bytes(LINK_UART, f, 6 + len);
}

static void voice_task(void *arg)
{
    static int16_t out[1024];
    int16_t prev = 0;
    for (;;) {
        size_t n = 0;
        uint8_t *d = xRingbufferReceiveUpTo(s_voice_rb, &n, pdMS_TO_TICKS(100), 480);
        if (!d) {
            if (s_voice_active && esp_timer_get_time() - s_voice_last_rx_us > 1000000) {
                xSemaphoreTake(s_spk_mtx, portMAX_DELAY);
                spk_close();
                s_voice_active = false;
                xSemaphoreGive(s_spk_mtx);
            }
            continue;
        }
        xSemaphoreTake(s_spk_mtx, portMAX_DELAY);
        if (!s_voice_active) { spk_close(); s_voice_active = true; }
        if (!s_open || s_open_rate != VOICE_RATE) {
            spk_close();
            if (!spk_open(VOICE_RATE)) { xSemaphoreGive(s_spk_mtx); vRingbufferReturnItem(s_voice_rb, d); vTaskDelay(pdMS_TO_TICKS(200)); continue; }
            esp_codec_dev_set_out_vol(s_spk, VOICE_VOL);
        }
        const int16_t *s = (const int16_t *)d;
        int m = n / 2; if (m > 512) m = 512;
        int64_t e = 0;
        for (int i = 0; i < m; i++) {            /* 8 kHz -> 16 kHz por interpolacao */
            out[2 * i]     = (int16_t)(((int)prev + s[i]) / 2);
            out[2 * i + 1] = s[i];
            prev = s[i];
            e += (int)s[i] * s[i];
        }
        s_spk_rms = m ? (int)sqrtf((float)(e / m)) : 0;
        esp_codec_dev_write(s_spk, out, m * 4);
        xSemaphoreGive(s_spk_mtx);
        vRingbufferReturnItem(s_voice_rb, d);
    }
}

#if CALL_MIC
static esp_codec_dev_handle_t s_mic;

/* Le os microfones do ecra (ES7210) a 16 kHz, passa a 8 kHz mono e envia ao ESP32.
 * Sem cancelamento de eco por hardware, baixamos o microfone enquanto o altifalante fala. */
static void mic_task(void *arg)
{
    static int16_t in[480];       /* 120 amostras a 8 kHz = 240 a 16 kHz, estereo */
    static int16_t out[120];
    bool open = false;
    float duck = 1.0f;
    for (;;) {
        if (!s_voice_active) {
            if (open) { esp_codec_dev_close(s_mic); open = false; }
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        if (!open) {
            if (!s_mic) s_mic = bsp_audio_codec_microphone_init();
            if (!s_mic) { ESP_LOGW(TAG, "microfones indisponiveis"); vTaskDelay(pdMS_TO_TICKS(2000)); continue; }
            esp_codec_dev_sample_info_t fs = { .sample_rate = VOICE_RATE, .channel = 2, .bits_per_sample = 16 };
            if (esp_codec_dev_open(s_mic, &fs) != ESP_CODEC_DEV_OK) { ESP_LOGW(TAG, "microfone: falhou abrir"); vTaskDelay(pdMS_TO_TICKS(2000)); continue; }
            esp_codec_dev_set_in_gain(s_mic, 30.0f);
            open = true;
        }
        if (esp_codec_dev_read(s_mic, in, sizeof(in)) != ESP_CODEC_DEV_OK) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }
        float target = (s_spk_rms > 1500) ? 0.12f : 1.0f;
        duck += (target - duck) * 0.3f;
        for (int i = 0; i < 120; i++) {
            int a = in[4 * i], b = in[4 * i + 2];    /* canal esquerdo, duas amostras seguidas */
            int v = (int)(((a + b) / 2) * duck * 2.0f);
            out[i] = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
        }
        send_frame(BT_T_MIC, out, sizeof(out));
    }
}
#endif

/* ---------------- API ---------------- */
void bt_link_cmd(uint8_t cmd)
{
    uint8_t f[7] = { BT_SYNC0, BT_SYNC1, BT_T_CMD, 1, 0, cmd, 0 };
    f[6] = f[2] ^ f[3] ^ f[4] ^ f[5];
    uart_write_bytes(LINK_UART, f, sizeof(f));
}

void bt_link_get(bt_info_t *out)
{
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    *out = s_info;
    xSemaphoreGive(s_mtx);
    out->link_ok = (esp_timer_get_time() - s_last_rx_us) < 3000000 && s_last_rx_us != 0;
}

void bt_link_start(void)
{
    s_mtx = xSemaphoreCreateMutex();
    s_audio_rb = xRingbufferCreate(AUDIO_RB_SIZE, RINGBUF_TYPE_BYTEBUF);
    s_voice_rb = xRingbufferCreate(8 * 1024, RINGBUF_TYPE_BYTEBUF);
    s_spk_mtx = xSemaphoreCreateMutex();
    uart_config_t uc = {
        .baud_rate = BT_BAUD, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(LINK_UART, 16384, 512, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(LINK_UART, &uc));
    ESP_ERROR_CHECK(uart_set_pin(LINK_UART, LINK_TX_PIN, LINK_RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    xTaskCreate(rx_task, "bt_rx", 6144, NULL, 12, NULL);
    xTaskCreate(audio_task, "bt_audio", 6144, NULL, 11, NULL);
    xTaskCreate(voice_task, "bt_voice", 6144, NULL, 11, NULL);
#if CALL_MIC
    xTaskCreate(mic_task, "bt_mic", 6144, NULL, 10, NULL);
#endif
    ESP_LOGI(TAG, "ligacao BT iniciada (UART%d TX=%d RX=%d)", LINK_UART, LINK_TX_PIN, LINK_RX_PIN);
}
