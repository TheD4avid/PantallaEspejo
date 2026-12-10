/* Pantalla Espejo 2.0 — cliente Windows (M3).
 *
 * Flujo (ver docs/ARQUITECTURA.md):
 *   1. Lee la configuración (%APPDATA%\Pantalla Espejo\Pantalla Espejo.ini,
 *      compatible con la 1.x) — M6; por ahora el preset por defecto.
 *   2. Busca el teléfono por USB (protocolo ADB en proceso, M2).
 *   3. Sube el servidor .jar y lo arranca con app_process (M2/M3).
 *   4. Reenvía el socket localabstract y manda CONFIG (M2/M3).
 *   5. Decodifica vídeo (FFmpeg) y lo dibuja (SDL3). Audio en M4,
 *      control en M5, menú en M6.
 */
#define WIN32_LEAN_AND_MEAN
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include <SDL3/SDL.h>

#include "protocol.h"
#include "adb.h"
#include "video.h"
#include "audio.h"
#include "control.h"
#include "record.h"
#include "menu.h"

static const char *APP_NAME = "Pantalla Espejo";
static const char *APP_VERSION = "2.0-dev (M6)";
static const char *SERVER_JAR_NAME = "PantallaEspejo-server.jar";
static const char *SERVER_REMOTE = "/data/local/tmp/pantalla-espejo-server.jar";

/* Config por defecto: mismo preset que la 1.2. */
static pe_config default_config(void) {
    pe_config c;
    memset(&c, 0, sizeof(c));
    c.max_size = 2400;      /* 1080p real en el POCO F6 Pro */
    c.max_fps = 60;
    c.codec = PE_CODEC_H264;
    c.bitrate = 12000000;   /* 12 Mbps */
    c.audio_mode = PE_AUDIO_MIRROR;
    c.audio_codec = PE_AUDIO_OPUS;
    c.screen_off = 0;
    c.stay_awake = 1;       /* como la 1.x: mantener despierto */
    return c;
}

/* Lee %APPDATA%\Pantalla Espejo\Pantalla Espejo.ini (mismo formato que
 * la 1.x, sección "PantallaEspejo"), para que los ajustes de David se
 * conserven al pasar a la 2.0. */
static void load_ini_config(pe_config *c) {
    char appdata[MAX_PATH];
    if (!GetEnvironmentVariableA("APPDATA", appdata, sizeof(appdata))) return;
    char ini[MAX_PATH];
    snprintf(ini, sizeof(ini), "%s\\Pantalla Espejo\\Pantalla Espejo.ini", appdata);
    int res = GetPrivateProfileIntA("PantallaEspejo", "Resolution", 1080, ini);
    c->max_size = (res == 720) ? 1280 : (res == 1440) ? 3200 : 2400;
    c->max_fps = (uint8_t)GetPrivateProfileIntA("PantallaEspejo", "Fps", c->max_fps, ini);
    c->codec = GetPrivateProfileIntA("PantallaEspejo", "H265", 0, ini)
        ? PE_CODEC_H265 : PE_CODEC_H264;
    int mbps = GetPrivateProfileIntA("PantallaEspejo", "Bitrate", 12, ini);
    c->bitrate = (uint32_t)(mbps * 1000000);
    c->audio_mode = (uint8_t)GetPrivateProfileIntA("PantallaEspejo", "AudioMode", 0, ini);
    c->audio_codec = GetPrivateProfileIntA("PantallaEspejo", "AudioAAC", 0, ini)
        ? PE_AUDIO_AAC : PE_AUDIO_OPUS;
    c->fullscreen = (uint8_t)GetPrivateProfileIntA("PantallaEspejo", "Fullscreen", 0, ini);
    c->always_on_top = (uint8_t)GetPrivateProfileIntA("PantallaEspejo", "AlwaysOnTop", 0, ini);
    c->borderless = (uint8_t)GetPrivateProfileIntA("PantallaEspejo", "Borderless", 0, ini);
    c->screen_off = (uint8_t)GetPrivateProfileIntA("PantallaEspejo", "TurnScreenOff", 0, ini);
    c->stay_awake = (uint8_t)GetPrivateProfileIntA("PantallaEspejo", "StayAwake", 1, ini);
    c->wifi = (uint8_t)GetPrivateProfileIntA("PantallaEspejo", "Wifi", 0, ini);
    GetPrivateProfileStringA("PantallaEspejo", "WifiIp", "", c->wifi_ip, sizeof(c->wifi_ip), ini);
    c->readonly = (uint8_t)GetPrivateProfileIntA("PantallaEspejo", "ReadOnly", 0, ini);
    c->record = (uint8_t)GetPrivateProfileIntA("PantallaEspejo", "Record", 0, ini);
}

/* Guarda la configuración en el .ini (mismo formato que la 1.x).
 * No existe WritePrivateProfileIntA: los enteros se escriben como texto. */
static void ini_int(const char *key, int value, const char *ini) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%d", value);
    WritePrivateProfileStringA("PantallaEspejo", key, buf, ini);
}

static void save_ini_config(const pe_config *c) {
    char appdata[MAX_PATH];
    if (!GetEnvironmentVariableA("APPDATA", appdata, sizeof(appdata))) return;
    char ini[MAX_PATH];
    snprintf(ini, sizeof(ini), "%s\\Pantalla Espejo\\Pantalla Espejo.ini", appdata);
    char dir[MAX_PATH];
    snprintf(dir, sizeof(dir), "%s\\Pantalla Espejo", appdata);
    CreateDirectoryA(dir, NULL);
    ini_int("Resolution", c->max_size == 1280 ? 720 : c->max_size == 3200 ? 1440 : 1080, ini);
    ini_int("Fps", c->max_fps, ini);
    ini_int("H265", c->codec == PE_CODEC_H265, ini);
    ini_int("Bitrate", (int)(c->bitrate / 1000000), ini);
    ini_int("AudioMode", c->audio_mode, ini);
    ini_int("AudioAAC", c->audio_codec == PE_AUDIO_AAC, ini);
    ini_int("Fullscreen", c->fullscreen, ini);
    ini_int("AlwaysOnTop", c->always_on_top, ini);
    ini_int("Borderless", c->borderless, ini);
    ini_int("TurnScreenOff", c->screen_off, ini);
    ini_int("StayAwake", c->stay_awake, ini);
    ini_int("Wifi", c->wifi, ini);
    WritePrivateProfileStringA("PantallaEspejo", "WifiIp", c->wifi_ip, ini);
    ini_int("ReadOnly", c->readonly, ini);
    ini_int("Record", c->record, ini);
    ini_int("Configured", 1, ini);
}

static int g_restart_requested;
static pe_video *g_menu_video;

/* Handler del menú de la ventana del espejo (M6). */
static int menu_command(int id, pe_config *c, void *userdata) {
    (void)userdata;
    int restart = PE_MENU_OK;
    switch (id) {
    case PE_MENU_RES_1080: c->max_size = 2400; restart = PE_MENU_RESTART; break;
    case PE_MENU_RES_720: c->max_size = 1280; restart = PE_MENU_RESTART; break;
    case PE_MENU_RES_1440: c->max_size = 3200; restart = PE_MENU_RESTART; break;
    case PE_MENU_FPS_60: c->max_fps = 60; restart = PE_MENU_RESTART; break;
    case PE_MENU_FPS_30: c->max_fps = 30; restart = PE_MENU_RESTART; break;
    case PE_MENU_CODEC_H264: c->codec = PE_CODEC_H264; restart = PE_MENU_RESTART; break;
    case PE_MENU_CODEC_H265: c->codec = PE_CODEC_H265; restart = PE_MENU_RESTART; break;
    case PE_MENU_BITRATE_8: c->bitrate = 8000000; restart = PE_MENU_RESTART; break;
    case PE_MENU_BITRATE_12: c->bitrate = 12000000; restart = PE_MENU_RESTART; break;
    case PE_MENU_BITRATE_16: c->bitrate = 16000000; restart = PE_MENU_RESTART; break;
    case PE_MENU_AUDIO_MIRROR: c->audio_mode = PE_AUDIO_MIRROR; restart = PE_MENU_RESTART; break;
    case PE_MENU_AUDIO_DUP: c->audio_mode = PE_AUDIO_DUP; restart = PE_MENU_RESTART; break;
    case PE_MENU_AUDIO_NONE: c->audio_mode = PE_AUDIO_NONE; restart = PE_MENU_RESTART; break;
    case PE_MENU_AUDIO_OPUS: c->audio_codec = PE_AUDIO_OPUS; restart = PE_MENU_RESTART; break;
    case PE_MENU_AUDIO_AAC: c->audio_codec = PE_AUDIO_AAC; restart = PE_MENU_RESTART; break;
    case PE_MENU_FULLSCREEN:
        c->fullscreen = !c->fullscreen;
        if (g_menu_video) {
            SDL_Window *w = SDL_GetWindowFromID(pe_video_get_window_id(g_menu_video));
            if (w) SDL_SetWindowFullscreen(w, c->fullscreen);
        }
        break;
    case PE_MENU_ALWAYS_ON_TOP:
        c->always_on_top = !c->always_on_top;
        if (g_menu_video) {
            SDL_Window *w = SDL_GetWindowFromID(pe_video_get_window_id(g_menu_video));
            if (w) SDL_SetWindowAlwaysOnTop(w, c->always_on_top);
        }
        break;
    case PE_MENU_BORDERLESS:
        c->borderless = !c->borderless;
        if (g_menu_video) {
            SDL_Window *w = SDL_GetWindowFromID(pe_video_get_window_id(g_menu_video));
            if (w) SDL_SetWindowBordered(w, !c->borderless);
        }
        break;
    case PE_MENU_SCREEN_OFF: c->screen_off = !c->screen_off; restart = PE_MENU_RESTART; break;
    case PE_MENU_STAY_AWAKE: c->stay_awake = !c->stay_awake; restart = PE_MENU_RESTART; break;
    case PE_MENU_WIFI:
        c->wifi = !c->wifi;
        if (c->wifi && !c->wifi_ip[0]) {
            printf("WiFi: pon la IP del teléfono en Conexión (configurador).\n");
        }
        restart = PE_MENU_RESTART; /* el transporte se elige al conectar */
        break;
    case PE_MENU_READONLY: c->readonly = !c->readonly; restart = PE_MENU_RESTART; break;
    case PE_MENU_RECORD: c->record = !c->record; break; /* se aplica en vivo */
    case PE_MENU_STOP: g_restart_requested = -1; break; /* detener: salir */
    default: break;
    }
    save_ini_config(c);
    if (restart == PE_MENU_RESTART) g_restart_requested = 1;
    return restart;
}

/* Argumentos de línea de comandos (tienen prioridad sobre el .ini). */
static int parse_args(int argc, char **argv, pe_config *c) {
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) return 1;
        if (strcmp(a, "--max-size") == 0 && i + 1 < argc) c->max_size = (uint16_t)atoi(argv[++i]);
        else if (strcmp(a, "--max-fps") == 0 && i + 1 < argc) c->max_fps = (uint8_t)atoi(argv[++i]);
        else if (strcmp(a, "--video-codec") == 0 && i + 1 < argc) {
            c->codec = (strcmp(argv[++i], "h265") == 0) ? PE_CODEC_H265 : PE_CODEC_H264;
        }
        else if (strcmp(a, "--video-bit-rate") == 0 && i + 1 < argc) c->bitrate = (uint32_t)atoi(argv[++i]);
        else if (strcmp(a, "--audio-mode") == 0 && i + 1 < argc) {
            const char *m = argv[++i];
            c->audio_mode = (strcmp(m, "dup") == 0) ? PE_AUDIO_DUP
                : (strcmp(m, "none") == 0) ? PE_AUDIO_NONE : PE_AUDIO_MIRROR;
        }
        else if (strcmp(a, "--audio-codec") == 0 && i + 1 < argc) {
            c->audio_codec = (strcmp(argv[++i], "aac") == 0) ? PE_AUDIO_AAC : PE_AUDIO_OPUS;
        }
        else if (strcmp(a, "--fullscreen") == 0) c->fullscreen = 1;
        else if (strcmp(a, "--always-on-top") == 0) c->always_on_top = 1;
        else if (strcmp(a, "--borderless") == 0) c->borderless = 1;
        else if (strcmp(a, "--turn-screen-off") == 0) c->screen_off = 1;
        else if (strcmp(a, "--stay-awake") == 0) c->stay_awake = 1;
        else if (strcmp(a, "--no-stay-awake") == 0) c->stay_awake = 0;
        else if (strcmp(a, "--read-only") == 0) c->readonly = 1;
        else if (strcmp(a, "--record") == 0) c->record = 1;
        else if (strcmp(a, "--wifi") == 0) c->wifi = 1;
        else if (strcmp(a, "--wifi-ip") == 0 && i + 1 < argc) {
            snprintf(c->wifi_ip, sizeof(c->wifi_ip), "%s", argv[++i]);
        }
        else {
            fprintf(stderr, "Argumento desconocido: %s (usa --help)\n", a);
            return 1;
        }
    }
    return 0;
}

static void print_help(void) {
    printf("Uso: Pantalla Espejo.exe [opciones]\n"
           "  --max-size N        lado largo máximo (2400 = 1080p)\n"
           "  --max-fps N         60 o 30\n"
           "  --video-codec h264|h265\n"
           "  --video-bit-rate N  bits por segundo\n"
           "  --audio-mode mirror|dup|none\n"
           "  --audio-codec opus|aac\n"
           "  --fullscreen        --always-on-top  --borderless\n"
           "  --turn-screen-off   --stay-awake / --no-stay-awake\n"
           "  --read-only         --record  --wifi --wifi-ip IP\n"
           "  --list-devices      lista los Android conectados y sale\n");
}

/* Ejecuta un comando shell en el teléfono y guarda su salida (sin
 * \r\n ni espacios finales). Devuelve 0 o -1. */
static int run_shell(adb_conn *c, const char *cmd, char *out, size_t cap) {
    char service[512];
    snprintf(service, sizeof(service), "shell:%s", cmd);
    int ch = adb_open(c, service);
    if (ch < 0) return -1;
    size_t n = 0;
    for (;;) {
        uint8_t buf[512];
        int r = adb_read(c, ch, buf, sizeof(buf), 5000);
        if (r <= 0) break;
        if (n + (size_t)r < cap - 1) {
            memcpy(out + n, buf, (size_t)r);
            n += (size_t)r;
        }
    }
    out[n] = '\0';
    adb_close_channel(c, ch);
    while (n > 0 && (out[n - 1] == '\r' || out[n - 1] == '\n' ||
                     out[n - 1] == ' ' || out[n - 1] == '\t')) {
        out[--n] = '\0';
    }
    return 0;
}

/* --list-devices: lista los Android conectados con marca y modelo, una
 * línea por dispositivo ("serial marca modelo"), y sale. Lo usa el
 * configurador para detectar el dispositivo sin adb.exe. */
static int list_devices(void) {
    adb_device *devs = NULL;
    int n = adb_list_devices(&devs);
    if (n <= 0) {
        printf("Sin dispositivos.\n");
        return 0;
    }
    for (int i = 0; i < n; i++) {
        char brand[64] = {0}, model[64] = {0};
        adb_conn *conn = NULL;
        int r = adb_connect(&devs[i], NULL, &conn);
        if (r == 0 && conn) {
            run_shell(conn, "getprop ro.product.brand", brand, sizeof(brand));
            run_shell(conn, "getprop ro.product.model", model, sizeof(model));
            adb_disconnect(conn);
        }
        printf("%s %s %s\n", devs[i].serial, brand, model);
    }
    adb_free_devices(devs, n);
    return 0;
}

/* Ruta del .jar del servidor (junto al .exe). */
static int server_jar_path(char *out, size_t cap) {
    char exe[MAX_PATH];
    if (!GetModuleFileNameA(NULL, exe, sizeof(exe))) return -1;
    char *slash = strrchr(exe, '\\');
    if (!slash) return -1;
    size_t dir_len = (size_t)(slash - exe) + 1;
    if (dir_len + strlen(SERVER_JAR_NAME) + 1 > cap) return -1;
    memcpy(out, exe, dir_len);
    strcpy(out + dir_len, SERVER_JAR_NAME);
    return 0;
}

/* Lector de tramas con timeout corto (para que el bucle de eventos de SDL
 * siga corriendo y el control responda aunque la pantalla esté quieta).
 * Devuelve el tipo, -1 si se cortó la conexión, -2 si no llegó nada en
 * este intento. *body con el cuerpo (reservado con malloc, liberar con
 * free) y *len con su longitud. El estado (cabecera/cuerpo parcial) se
 * conserva entre llamadas. */
static int read_frame(adb_conn *c, int channel, uint8_t **body, uint32_t *len) {
    static uint8_t hdr[5];
    static int hdr_got = 0;
    static uint8_t *buf = NULL;
    static uint32_t buf_len = 0, buf_got = 0;

    /* Fase 1: cabecera (5 bytes). */
    while (hdr_got < 5) {
        int r = adb_read(c, channel, hdr + hdr_got, 5 - (size_t)hdr_got, 50);
        if (r <= 0) {
            if (!adb_channel_open(c, channel)) return -1;
            return -2; /* timeout: no llegó nada (se conserva lo parcial) */
        }
        hdr_got += r;
    }
    uint32_t n = ((uint32_t)hdr[1] << 24) | ((uint32_t)hdr[2] << 16)
               | ((uint32_t)hdr[3] << 8) | hdr[4];
    if (n > PE_MAX_FRAME) return -1;
    if (buf == NULL) {
        buf = (uint8_t *)malloc(n > 0 ? n : 1);
        if (!buf) return -1;
        buf_len = n;
        buf_got = 0;
    }
    /* Fase 2: cuerpo. */
    while (buf_got < buf_len) {
        int r = adb_read(c, channel, buf + buf_got, buf_len - buf_got, 50);
        if (r <= 0) {
            if (!adb_channel_open(c, channel)) {
                free(buf);
                buf = NULL;
                buf_len = buf_got = 0;
                hdr_got = 0;
                return -1;
            }
            return -2;
        }
        buf_got += (uint32_t)r;
    }
    *body = buf;
    *len = buf_len;
    buf = NULL;
    buf_len = buf_got = 0;
    hdr_got = 0;
    return hdr[0];
}

/* Drena la salida del shell del servidor (sus mensajes de registro) y la
 * muestra. No bloquea (timeout corto). */
static void drain_server_log(adb_conn *c, int shell_ch) {
    uint8_t buf[1024];
    for (;;) {
        int r = adb_read(c, shell_ch, buf, sizeof(buf) - 1, 10);
        if (r <= 0) return;
        buf[r] = 0;
        fputs((char *)buf, stdout);
        fflush(stdout);
    }
}

/* Una sesión de espejo: conecta, arranca el servidor y muestra el vídeo.
 * Devuelve 1 si hay que reiniciar la sesión (cambio de config en el menú),
 * 0 si hay que salir, -1 si hubo un error fatal. */
static int run_session(pe_config *cfg) {
    g_restart_requested = 0;

    char jar_path[MAX_PATH];
    if (server_jar_path(jar_path, sizeof(jar_path)) != 0) {
        fprintf(stderr, "No se encontró %s junto al .exe\n", SERVER_JAR_NAME);
        return -1;
    }
    FILE *jf = fopen(jar_path, "rb");
    if (!jf) {
        fprintf(stderr, "No se encontró el servidor: %s\n", jar_path);
        fprintf(stderr, "Copia %s junto al .exe.\n", SERVER_JAR_NAME);
        return -1;
    }
    fclose(jf);

    /* --- M2/M6: conectar por ADB (WiFi si se pidió, si no USB) --- */
    adb_device *devs = NULL;
    int n = 0;
    adb_conn *conn = NULL;
    int r = -1;
    if (cfg->wifi && cfg->wifi_ip[0]) {
        printf("Conectando por WiFi a %s:5555...\n", cfg->wifi_ip);
        r = adb_connect_tcp(cfg->wifi_ip, 5555, NULL, &conn);
        if (r != 0) {
            /* El teléfono aún no está en modo TCP: activarlo por USB. */
            printf("WiFi no responde; activando el modo TCP por USB...\n");
            n = adb_list_devices(&devs);
            if (n > 0) {
                adb_conn *usb = NULL;
                if (adb_connect(&devs[0], NULL, &usb) == 0) {
                    if (adb_tcpip(usb, 5555) == 0) {
                        printf("Modo TCP activado; reintentando por WiFi...\n");
                        Sleep(1500);
                    }
                    adb_disconnect(usb);
                }
                r = adb_connect_tcp(cfg->wifi_ip, 5555, NULL, &conn);
            }
        }
        if (r != 0) {
            printf("No se pudo conectar por WiFi; usando USB.\n");
            conn = NULL;
        } else {
            printf("Conectado por WiFi (sin adb.exe).\n");
        }
    }
    if (!conn) {
        if (!devs) n = adb_list_devices(&devs);
        if (n <= 0) {
            printf("No hay ningún Android con depuración USB conectado.\n");
            printf("Conecta el teléfono por USB y activa la depuración USB.\n");
            return -1;
        }
        printf("%d dispositivo(s) con depuración USB.\n", n);
        r = adb_connect(&devs[0], NULL, &conn);
        if (r == 1) {
            printf("El teléfono pide autorización. Acepta el diálogo\n");
            printf("\"¿Permitir depuración USB?\" en el teléfono y vuelve a intentarlo.\n");
            adb_free_devices(devs, n);
            return -1;
        }
        if (r != 0 || !conn) {
            printf("No se pudo conectar por ADB.\n");
            adb_free_devices(devs, n);
            return -1;
        }
        printf("Conectado por ADB (sin adb.exe).\n");
    }

    /* --- M3: subir y arrancar el servidor --- */
    printf("Subiendo el servidor al teléfono...\n");
    if (adb_push_file(conn, jar_path, SERVER_REMOTE) != 0) {
        printf("No se pudo subir el servidor.\n");
        adb_disconnect(conn);
        adb_free_devices(devs, n);
        return -1;
    }
    char cmd[512];
    snprintf(cmd, sizeof(cmd),
             "shell:CLASSPATH=%s app_process / com.pantallaespejo.Server", SERVER_REMOTE);
    int shell_ch = adb_open(conn, cmd);
    if (shell_ch < 0) {
        printf("No se pudo arrancar el servidor.\n");
        adb_disconnect(conn);
        adb_free_devices(devs, n);
        return -1;
    }
    printf("Servidor arrancado.\n");

    /* --- M3: reenviar el socket (con reintentos, el servidor tarda un
     * momento en escuchar) --- */
    int sock_ch = -1;
    for (int i = 0; i < 20 && sock_ch < 0; i++) {
        Sleep(250);
        sock_ch = adb_open(conn, "localabstract:pantalla-espejo");
    }
    if (sock_ch < 0) {
        printf("No se pudo reenviar el socket del servidor.\n");
        drain_server_log(conn, shell_ch);
        adb_close_channel(conn, shell_ch);
        adb_disconnect(conn);
        adb_free_devices(devs, n);
        return -1;
    }
    printf("Socket reenviado.\n");

    /* --- M3: CONFIG --- */
    uint8_t cfg_body[12];
    pe_build_config(cfg_body, cfg);
    if (pe_send_frame(conn, sock_ch, PE_MSG_CONFIG, cfg_body, sizeof(cfg_body)) != 0) {
        printf("No se pudo mandar CONFIG.\n");
        adb_close_channel(conn, sock_ch);
        adb_close_channel(conn, shell_ch);
        adb_disconnect(conn);
        adb_free_devices(devs, n);
        return -1;
    }

    pe_video *video = pe_video_create(cfg, APP_NAME);
    if (!video) {
        printf("No se pudo crear el vídeo.\n");
        adb_close_channel(conn, sock_ch);
        adb_close_channel(conn, shell_ch);
        adb_disconnect(conn);
        adb_free_devices(devs, n);
        return -1;
    }

    /* M4: audio (si el servidor lo manda; si falla, sigue solo el vídeo). */
    pe_audio *audio = NULL;
    if (cfg->audio_mode != PE_AUDIO_NONE) {
        audio = pe_audio_create();
        if (!audio) {
            printf("No se pudo crear el audio; sigue solo el vídeo.\n");
        }
    }

    /* M5: control (ratón/teclado -> teléfono), salvo solo lectura. */
    pe_control *control = NULL;
    if (!cfg->readonly) {
        control = pe_control_create(conn, sock_ch);
    }
    SDL_Window *video_window = SDL_GetWindowFromID(pe_video_get_window_id(video));
    if (video_window) SDL_StartTextInput(video_window);

    /* M6: barra de menú en la ventana del espejo. */
    g_menu_video = video;
    pe_menu_install(video_window, cfg, menu_command, NULL);

    /* M6: grabación MP4 (se crea al llegar el primer frame de vídeo). */
    pe_record *record = NULL;

    /* --- Bucle principal --- */
    int running = 1;
    uint64_t frames = 0;
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) running = 0;
            int vw, vh;
            pe_video_get_size(video, &vw, &vh);
            pe_control_handle_sdl_event(control, &ev, vw, vh,
                                        pe_video_get_window_id(video));
        }
        if (!running) break;
        if (g_restart_requested != 0) break;
        if (!cfg->record && record) {
            printf("Grabación guardada en: %s\n", pe_record_path(record));
            pe_record_close(record);
            record = NULL;
        }

        uint8_t *body = NULL;
        uint32_t len = 0;
        int type = read_frame(conn, sock_ch, &body, &len);
        if (type == -2) {
            /* Sin datos en este intento: seguir (los eventos de SDL ya
             * se procesaron arriba). */
            drain_server_log(conn, shell_ch);
            continue;
        }
        if (type < 0) {
            printf("Se cortó la conexión con el servidor.\n");
            drain_server_log(conn, shell_ch);
            break;
        }
        switch (type) {
        case PE_MSG_VIDEO: {
            if (len >= 9) {
                uint64_t pts = 0;
                for (int i = 0; i < 8; i++) pts = (pts << 8) | body[i];
                pe_video_feed(video, body + 9, len - 9, pts, body[8]);
                frames++;
                if (cfg->record) {
                    if (!record) {
                        record = pe_record_create(cfg->codec, cfg->max_fps,
                                cfg->audio_mode != PE_AUDIO_NONE);
                    }
                    if (record) {
                        pe_record_write_video(record, body + 9, len - 9, pts, body[8]);
                    }
                }
            }
            break;
        }
        case PE_MSG_INFO: {
            /* marca (1 byte len + texto) + modelo + w(2) + h(2) + fps(1) */
            if (len >= 2) {
                int bl = body[0];
                int ml = (bl + 2 < (int)len) ? body[bl + 1] : 0;
                char brand[64] = {0}, model[64] = {0};
                if (bl > 0 && bl + 1 <= (int)len) {
                    memcpy(brand, body + 1, bl < 63 ? bl : 63);
                }
                if (ml > 0 && bl + 2 + ml <= (int)len) {
                    memcpy(model, body + bl + 2, ml < 63 ? ml : 63);
                }
                char title[160];
                snprintf(title, sizeof(title), "%s - %s %s", APP_NAME, brand, model);
                pe_video_set_title(video, title);
                printf("Teléfono: %s %s\n", brand, model);
            }
            break;
        }
        case PE_MSG_AUDIO: {
            if (audio && len >= 8) {
                uint64_t pts = 0;
                for (int i = 0; i < 8; i++) pts = (pts << 8) | body[i];
                pe_audio_feed(audio, body + 8, len - 8, pts);
                if (record) pe_record_write_audio(record, body + 8, len - 8, pts);
            }
            break;
        }
        case PE_MSG_PING:
            pe_send_frame(conn, sock_ch, PE_MSG_PING, NULL, 0);
            break;
        case PE_MSG_ERROR:
            if (len >= 1) {
                printf("Error del servidor (%d): %.*s\n", body[0], (int)len - 1, body + 1);
            }
            break;
        default:
            /* Otros: se ignoran por ahora. */
            break;
        }
        free(body);
        drain_server_log(conn, shell_ch);
    }
    printf("Espejo terminado (%llu frames de vídeo).\n", (unsigned long long)frames);

    pe_menu_uninstall(video_window);
    g_menu_video = NULL;
    pe_audio_destroy(audio);
    pe_control_destroy(control);
    if (record) {
        printf("Grabación guardada en: %s\n", pe_record_path(record));
        pe_record_close(record);
    }
    pe_video_destroy(video);
    adb_close_channel(conn, sock_ch);
    adb_close_channel(conn, shell_ch);
    adb_disconnect(conn);
    adb_free_devices(devs, n);
    if (g_restart_requested == -1) return 0; /* Detener espejo: salir */
    return g_restart_requested ? 1 : 0;
}

/* Punto de entrada: lee la config, abre SDL y repite sesiones mientras el
 * menú pida reiniciar (cambio de resolución, fps, códec, audio...). */
int main(int argc, char **argv) {
    printf("%s %s — motor propio\n", APP_NAME, APP_VERSION);

    /* --list-devices sale antes de abrir SDL ni leer la configuración. */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--list-devices") == 0) return list_devices();
    }

    pe_config cfg = default_config();
    load_ini_config(&cfg); /* ajustes guardados de la 1.x, si existen */
    if (parse_args(argc, argv, &cfg) != 0) {
        print_help();
        return 0;
    }

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }

    int r;
    do {
        r = run_session(&cfg);
    } while (r == 1);
    SDL_Quit();
    return r < 0 ? 1 : 0;
}
