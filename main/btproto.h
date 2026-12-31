/* Protocolo UART entre o ESP32 (Bluetooth) e o ESP32-P4 (ecra).
 * Trama: A5 5A | tipo | len_lo len_hi | dados... | xor (tipo^len^dados)
 * Este ficheiro e igual nos dois projetos. */
#pragma once
#define BT_SYNC0 0xA5
#define BT_SYNC1 0x5A
#define BT_MAX_PAYLOAD 1100
#define BT_BAUD 3000000

/* ESP32 -> P4 */
#define BT_T_AUDIO 0x01 /* PCM s16 little-endian, estereo (ou mono, ver STATE) */
#define BT_T_META  0x02 /* attr(1=titulo 2=artista 3=album 4=duracao ms em texto) + texto */
#define BT_T_STATE 0x03 /* conn(1) play(1: 0 parado 1 a tocar 2 pausa) rate(4 LE) ch(1) */
#define BT_T_POS   0x04 /* posicao em ms (4 LE) */
#define BT_T_CALL  0x05 /* estado(1: 0 nada 1 a tocar 2 em chamada 3 a marcar) 0(1) numero (texto) */
#define BT_T_SCO   0x06 /* voz da chamada, PCM s16 mono 8 kHz (telemovel -> ecra) */
/* P4 -> ESP32 */
#define BT_T_CMD   0x10 /* 1 play, 2 pausa, 3 seguinte, 4 anterior, 5 rejeitar chamada, 6 atender */
#define BT_T_MIC   0x11 /* voz da chamada, PCM s16 mono 8 kHz (microfones -> telemovel) */
