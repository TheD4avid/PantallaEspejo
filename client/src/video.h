/* Decodificación de vídeo (M3) y audio (M4) con FFmpeg + SDL3.
 * El vídeo llega en Annex B (con SPS/PPS en cada keyframe) para que el
 * decodificador no necesite estado previo. Decodificación por hardware
 * D3D11VA en Windows.
 */
#ifndef PANTALLA_VIDEO_H
#define PANTALLA_VIDEO_H

#include <stdint.h>
#include <stddef.h>

#include "protocol.h"

typedef struct pe_video pe_video;

/* Crea el decodificador (H.264 o H.265) y la ventana SDL. */
pe_video *pe_video_create(const pe_config *cfg, const char *title);
/* Alimenta un paquete Annex B; dibuja el frame cuando esté listo. */
int pe_video_feed(pe_video *v, const uint8_t *data, size_t len, uint64_t pts_us, int keyframe);
/* Cambia el título de la ventana (marca + modelo del teléfono). */
void pe_video_set_title(pe_video *v, const char *title);
/* Tamaño actual del vídeo (0 si aún no llegó ningún frame). */
void pe_video_get_size(pe_video *v, int *w, int *h);
/* ID de la ventana SDL (para filtrar eventos de ratón/teclado). */
unsigned int pe_video_get_window_id(pe_video *v);
void pe_video_destroy(pe_video *v);

#endif
