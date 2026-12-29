#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    char title[72], artist[72], album[48];
    uint8_t conn;      /* telemovel ligado */
    uint8_t play;      /* 0 parado, 1 a tocar, 2 pausa */
    uint8_t link_ok;   /* o ESP32 esta a falar connosco */
    uint32_t pos_ms, len_ms;
    uint32_t rev;      /* sobe quando muda titulo/artista */
    uint32_t play_rev; /* sobe quando muda o estado play */
    uint8_t call;      /* 0 nada, 1 a tocar, 2 em chamada, 3 a marcar */
    char number[40];   /* numero de quem liga */
} bt_info_t;

void bt_link_start(void);
void bt_link_get(bt_info_t *out);
void bt_link_cmd(uint8_t cmd); /* 1 play, 2 pausa, 3 seguinte, 4 anterior, 5 rejeitar chamada, 6 atender */
