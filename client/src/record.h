/* Grabación MP4 (M6): mux con FFmpeg (libavformat).
 *
 * El servidor manda vídeo Annex B (SPS/PPS en cada keyframe) y audio
 * Opus. El MP4 necesita AVCC (longitudes de 4 bytes) y el extradata
 * (avcC/hvcC + OpusHead), que se construyen del primer keyframe.
 * El archivo queda en la carpeta Vídeos de Windows, como en la 1.x:
 * "Pantalla Espejo-AAAAMMDD-HHMMSS.mp4".
 */
#ifndef PANTALLA_RECORD_H
#define PANTALLA_RECORD_H

#include <stdint.h>
#include <stddef.h>

typedef struct pe_record pe_record;

/* Abre la grabación (crea el archivo y las pistas). fps: para la
 * duración de los frames de vídeo. audio: 1 si hay audio Opus. */
pe_record *pe_record_create(int video_codec, int fps, int audio);
/* Escribe un paquete Annex B de vídeo. keyframe: lleva SPS/PPS. */
int pe_record_write_video(pe_record *r, const uint8_t *data, size_t len,
                          uint64_t pts_us, int keyframe);
/* Escribe un paquete Opus. */
int pe_record_write_audio(pe_record *r, const uint8_t *data, size_t len,
                          uint64_t pts_us);
/* Ruta del archivo grabado. */
const char *pe_record_path(pe_record *r);
/* Cierra el archivo (escribe el trailer). */
void pe_record_close(pe_record *r);

#endif
