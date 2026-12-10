/* Menú en la ventana del espejo (M6, solo Windows).
 *
 * Como el parche de la 1.2 en scrcpy: la barra de menú es parte de la
 * ventana SDL (SetMenu sobre su HWND) y los comandos se interceptan con
 * SDL_SetWindowsMessageHook. Las opciones son las mismas del
 * configurador; las de ventana y grabación se aplican en vivo, las de
 * vídeo/audio piden reiniciar la sesión (el callback avisa a main.c).
 */
#ifndef PANTALLA_MENU_H
#define PANTALLA_MENU_H

#include <SDL3/SDL.h>

#include "protocol.h"

/* IDs de comando (los mismos del configurador 1.2). */
enum {
    PE_MENU_RES_1080 = 1101,
    PE_MENU_RES_720,
    PE_MENU_RES_1440,
    PE_MENU_FPS_60,
    PE_MENU_FPS_30,
    PE_MENU_CODEC_H264,
    PE_MENU_CODEC_H265,
    PE_MENU_BITRATE_8,
    PE_MENU_BITRATE_12,
    PE_MENU_BITRATE_16,
    PE_MENU_AUDIO_MIRROR,
    PE_MENU_AUDIO_DUP,
    PE_MENU_AUDIO_NONE,
    PE_MENU_AUDIO_OPUS,
    PE_MENU_AUDIO_AAC,
    PE_MENU_FULLSCREEN,
    PE_MENU_ALWAYS_ON_TOP,
    PE_MENU_BORDERLESS,
    PE_MENU_SCREEN_OFF,
    PE_MENU_STAY_AWAKE,
    PE_MENU_WIFI,
    PE_MENU_READONLY,
    PE_MENU_RECORD,
    PE_MENU_STOP
};

/* Resultado de un comando del menú. */
#define PE_MENU_OK      0  /* aplicado (en vivo o guardado) */
#define PE_MENU_RESTART 1  /* hay que reiniciar la sesión con la nueva config */

/* El callback recibe el ID del comando y la config actual; devuelve
 * PE_MENU_OK o PE_MENU_RESTART. */
typedef int (*pe_menu_handler)(int id, pe_config *cfg, void *userdata);

/* Instala la barra de menú en la ventana SDL y el hook de mensajes.
 * Devuelve 0 o -1. */
int pe_menu_install(SDL_Window *window, pe_config *cfg,
                    pe_menu_handler handler, void *userdata);
/* Quita la barra de menú y el hook. */
void pe_menu_uninstall(SDL_Window *window);

#endif
