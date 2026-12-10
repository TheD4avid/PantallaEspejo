/* Protocolo v1 (ver docs/PROTOCOLO.md) — espejo del lado Java.
 * Trama: tipo (1 byte) + longitud (4 bytes big-endian) + cuerpo. */
#ifndef PANTALLA_PROTOCOL_H
#define PANTALLA_PROTOCOL_H

#include <stdint.h>
#include <stddef.h>

#define PE_MSG_CONFIG  0x01
#define PE_MSG_VIDEO   0x02
#define PE_MSG_AUDIO   0x03
#define PE_MSG_CONTROL 0x04
#define PE_MSG_INFO    0x05
#define PE_MSG_PING    0x06
#define PE_MSG_ERROR   0x07

#define PE_CODEC_H264 1
#define PE_CODEC_H265 2

#define PE_AUDIO_NONE   0
#define PE_AUDIO_MIRROR 1
#define PE_AUDIO_DUP    2

#define PE_AUDIO_OPUS 1
#define PE_AUDIO_AAC  2

#define PE_MAX_FRAME (16u * 1024u * 1024u)

typedef struct {
    uint16_t max_size;   /* lado largo máximo (2400 = 1080p) */
    uint8_t  max_fps;    /* 60 o 30 */
    uint8_t  codec;      /* 1 = H.264, 2 = H.265 */
    uint32_t bitrate;    /* bits/s */
    uint8_t  audio_mode; /* 0/1/2 */
    uint8_t  audio_codec;/* 1 = Opus, 2 = AAC */
    /* Banderas del servidor (byte 10 de CONFIG): */
    uint8_t  screen_off; /* 1 = apagar la pantalla del teléfono */
    uint8_t  stay_awake; /* 1 = mantener despierto */
    /* Solo del lado de la PC (no se mandan al servidor): */
    uint8_t  fullscreen;
    uint8_t  always_on_top;
    uint8_t  borderless;
    uint8_t  readonly;   /* 1 = no mandar control al teléfono */
    uint8_t  record;     /* 1 = grabar MP4 (M6) */
    uint8_t  wifi;       /* 1 = conectar por WiFi (M6) */
    char     wifi_ip[64];
} pe_config;

/* Serializa CONFIG (12 bytes: 10 + flags + reservado). */
static inline void pe_build_config(uint8_t out[12], const pe_config *c) {
    out[0] = (uint8_t)(c->max_size >> 8);
    out[1] = (uint8_t)c->max_size;
    out[2] = c->max_fps;
    out[3] = c->codec;
    out[4] = (uint8_t)(c->bitrate >> 24);
    out[5] = (uint8_t)(c->bitrate >> 16);
    out[6] = (uint8_t)(c->bitrate >> 8);
    out[7] = (uint8_t)c->bitrate;
    out[8] = c->audio_mode;
    out[9] = c->audio_codec;
    out[10] = (uint8_t)((c->screen_off ? 1 : 0) | (c->stay_awake ? 2 : 0));
    out[11] = 0; /* reservado */
}

#endif
