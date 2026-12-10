/* Reproducción de audio (M4): decodifica Opus con FFmpeg y lo saca por
 * SDL3 (48 kHz, estéreo, 16 bits). El servidor manda paquetes Opus con
 * pts (8 bytes) + flags (1 byte) + datos, igual que el vídeo.
 */
#ifndef PANTALLA_AUDIO_H
#define PANTALLA_AUDIO_H

#include <stdint.h>
#include <stddef.h>

typedef struct pe_audio pe_audio;

/* Crea el decodificador Opus y el stream de audio SDL. */
pe_audio *pe_audio_create(void);
/* Alimenta un paquete Opus; lo decodifica y lo pone en cola de salida. */
int pe_audio_feed(pe_audio *a, const uint8_t *data, size_t len, uint64_t pts_us);
void pe_audio_destroy(pe_audio *a);

#endif
