/* Menú en la ventana del espejo (M6, solo Windows).
 *
 * La barra se pone con SetMenu sobre el HWND de la ventana SDL; los
 * comandos llegan por el hook de mensajes de SDL (WM_COMMAND). Las
 * marcas se actualizan al abrir cada submenú (WM_INITMENUPOPUP).
 */
#define WIN32_LEAN_AND_MEAN
#include <stdio.h>
#include <windows.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>

#include "menu.h"

typedef struct {
    pe_config *cfg;
    pe_menu_handler handler;
    void *userdata;
    HMENU menu;
    HWND hwnd;
} menu_state;

static menu_state g_menu;

/* Acentos en literales ANSI: escapes octales (Windows-1252), nunca hex. */
static HMENU build_video_menu(void) {
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, PE_MENU_RES_1080, "1080p");
    AppendMenuA(m, MF_STRING, PE_MENU_RES_720, "720p");
    AppendMenuA(m, MF_STRING, PE_MENU_RES_1440, "1440p (nativa)");
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING, PE_MENU_FPS_60, "60 fps");
    AppendMenuA(m, MF_STRING, PE_MENU_FPS_30, "30 fps");
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING, PE_MENU_CODEC_H264, "H.264");
    AppendMenuA(m, MF_STRING, PE_MENU_CODEC_H265, "H.265");
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING, PE_MENU_BITRATE_8, "8 Mbps");
    AppendMenuA(m, MF_STRING, PE_MENU_BITRATE_12, "12 Mbps");
    AppendMenuA(m, MF_STRING, PE_MENU_BITRATE_16, "16 Mbps");
    return m;
}

static HMENU build_audio_menu(void) {
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, PE_MENU_AUDIO_MIRROR, "Espejo a la PC");
    AppendMenuA(m, MF_STRING, PE_MENU_AUDIO_DUP, "Tambi\351n en el tel\351fono");
    AppendMenuA(m, MF_STRING, PE_MENU_AUDIO_NONE, "Sin audio");
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING, PE_MENU_AUDIO_OPUS, "Opus");
    AppendMenuA(m, MF_STRING, PE_MENU_AUDIO_AAC, "AAC");
    return m;
}

static HMENU build_window_menu(void) {
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, PE_MENU_FULLSCREEN, "Pantalla completa");
    AppendMenuA(m, MF_STRING, PE_MENU_ALWAYS_ON_TOP, "Siempre encima");
    AppendMenuA(m, MF_STRING, PE_MENU_BORDERLESS, "Sin bordes");
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING, PE_MENU_SCREEN_OFF, "Apagar pantalla del tel\351fono");
    AppendMenuA(m, MF_STRING, PE_MENU_STAY_AWAKE, "Mantener despierto");
    return m;
}

static HMENU build_conn_menu(void) {
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, PE_MENU_WIFI, "WiFi (necesita la IP en Conexi\363n)");
    return m;
}

static HMENU build_control_menu(void) {
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, PE_MENU_READONLY, "Solo lectura (sin control)");
    return m;
}

static HMENU build_record_menu(void) {
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, PE_MENU_RECORD, "Grabar sesi\363n (MP4 en V\355deos)");
    return m;
}

static void check_item(UINT id, int checked) {
    CheckMenuItem(g_menu.menu, id, MF_BYCOMMAND | (checked ? MF_CHECKED : MF_UNCHECKED));
}

static void sync_menu(void) {
    pe_config *c = g_menu.cfg;
    if (!c) return;
    check_item(PE_MENU_RES_1080, c->max_size == 2400);
    check_item(PE_MENU_RES_720, c->max_size == 1280);
    check_item(PE_MENU_RES_1440, c->max_size == 3200);
    check_item(PE_MENU_FPS_60, c->max_fps == 60);
    check_item(PE_MENU_FPS_30, c->max_fps == 30);
    check_item(PE_MENU_CODEC_H264, c->codec == PE_CODEC_H264);
    check_item(PE_MENU_CODEC_H265, c->codec == PE_CODEC_H265);
    check_item(PE_MENU_BITRATE_8, c->bitrate == 8000000);
    check_item(PE_MENU_BITRATE_12, c->bitrate == 12000000);
    check_item(PE_MENU_BITRATE_16, c->bitrate == 16000000);
    check_item(PE_MENU_AUDIO_MIRROR, c->audio_mode == PE_AUDIO_MIRROR);
    check_item(PE_MENU_AUDIO_DUP, c->audio_mode == PE_AUDIO_DUP);
    check_item(PE_MENU_AUDIO_NONE, c->audio_mode == PE_AUDIO_NONE);
    check_item(PE_MENU_AUDIO_OPUS, c->audio_codec == PE_AUDIO_OPUS);
    check_item(PE_MENU_AUDIO_AAC, c->audio_codec == PE_AUDIO_AAC);
    check_item(PE_MENU_FULLSCREEN, c->fullscreen);
    check_item(PE_MENU_ALWAYS_ON_TOP, c->always_on_top);
    check_item(PE_MENU_BORDERLESS, c->borderless);
    check_item(PE_MENU_SCREEN_OFF, c->screen_off);
    check_item(PE_MENU_STAY_AWAKE, c->stay_awake);
    check_item(PE_MENU_WIFI, c->wifi);
    check_item(PE_MENU_READONLY, c->readonly);
    check_item(PE_MENU_RECORD, c->record);
}

static bool SDLCALL message_hook(void *userdata, MSG *msg) {
    (void)userdata;
    if (msg->message == WM_INITMENUPOPUP) {
        sync_menu();
        return true;
    }
    if (msg->message == WM_COMMAND) {
        int id = (int)(msg->wParam & 0xFFFF);
        if (id >= PE_MENU_RES_1080 && id <= PE_MENU_STOP && g_menu.handler) {
            /* El handler actualiza la config y devuelve PE_MENU_RESTART
             * si hay que reiniciar la sesión; main.c lo detecta por el
             * valor de retorno (no se cierra la ventana aquí). */
            g_menu.handler(id, g_menu.cfg, g_menu.userdata);
            sync_menu();
            return false; /* consumido: que SDL no lo procese */
        }
    }
    return true;
}

int pe_menu_install(SDL_Window *window, pe_config *cfg,
                    pe_menu_handler handler, void *userdata) {
    SDL_PropertiesID props = SDL_GetWindowProperties(window);
    void *hwnd = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    if (!hwnd) {
        fprintf(stderr, "Menú: no se pudo obtener el HWND de la ventana\n");
        return -1;
    }
    g_menu.cfg = cfg;
    g_menu.handler = handler;
    g_menu.userdata = userdata;
    g_menu.hwnd = (HWND)hwnd;

    HMENU bar = CreateMenu();
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)build_video_menu(), "V\355deo");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)build_audio_menu(), "Audio");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)build_window_menu(), "Ventana");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)build_conn_menu(), "Conexi\363n");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)build_control_menu(), "Control");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)build_record_menu(), "Grabar");
    AppendMenuA(bar, MF_STRING, PE_MENU_STOP, "Detener espejo");
    g_menu.menu = bar;
    SetMenu(g_menu.hwnd, bar);
    sync_menu();
    SDL_SetWindowsMessageHook(message_hook, NULL);
    return 0;
}

void pe_menu_uninstall(SDL_Window *window) {
    (void)window;
    SDL_SetWindowsMessageHook(NULL, NULL);
    if (g_menu.hwnd) SetMenu(g_menu.hwnd, NULL);
    if (g_menu.menu) DestroyMenu(g_menu.menu);
    memset(&g_menu, 0, sizeof(g_menu));
}
