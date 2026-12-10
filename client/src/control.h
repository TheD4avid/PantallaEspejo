/* Control (M5): manda eventos de ratón/teclado de SDL al teléfono como
 * tramas CONTROL del protocolo v1.
 *
 *  - Ratón: clic = toque (abajo/mover/arriba), rueda = scroll.
 *  - Teclado: teclas especiales (flechas, Enter, Retroceso, Esc=atrás)
 *    como tecla Android; caracteres imprimibles por TEXT_INPUT.
 */
#ifndef PANTALLA_CONTROL_H
#define PANTALLA_CONTROL_H

#include <SDL3/SDL.h>
#include <stdint.h>

#include "adb.h"

typedef struct pe_control pe_control;

/* Crea el remitente de control para un canal ADB ya abierto. */
pe_control *pe_control_create(adb_conn *conn, int channel);
/* Procesa un evento SDL (ratón/teclado/rueda) de la ventana del vídeo.
 * video_w/video_h: tamaño actual del vídeo (para mapear coordenadas).
 * Devuelve 1 si se mandó algo, 0 si no. */
int pe_control_handle_sdl_event(pe_control *ctl, const SDL_Event *ev,
                                int video_w, int video_h, SDL_WindowID window_id);
void pe_control_destroy(pe_control *ctl);

/* Envía una trama del protocolo (tipo + longitud BE + cuerpo). */
int pe_send_frame(adb_conn *c, int channel, uint8_t type,
                  const uint8_t *body, uint32_t len);

#endif
