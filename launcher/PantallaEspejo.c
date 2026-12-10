/*
 * PantallaEspejo.c
 *
 * Pantalla Espejo 2.0 - Configurador con barra de menú (motor propio,
 * reescrito desde cero: servidor Android + cliente Windows en C).
 *
 * Es la app principal: una ventana con barra de menú (Archivo, Vídeo,
 * Audio, Ventana, Conexión, Control, Grabar, Ayuda) donde se eligen las
 * opciones, un botón "Iniciar espejo" y un registro de lo que pasa. Al
 * iniciar, lanza el cliente 2.0 ("Pantalla Espejo.exe", que está junto
 * a ella) con las opciones elegidas como argumentos de línea de
 * comandos. El cliente ya no necesita adb.exe ni scrcpy: conecta por
 * ADB en proceso (libusb) y sube él mismo el servidor al teléfono.
 *
 * Es un programa GUI: no abre ninguna ventana de consola, y el cliente
 * se lanza con CREATE_NO_WINDOW, así que la única ventana que se ve es
 * el espejo. Los errores se muestran en la ventana y en el registro.
 *
 * Los ajustes se guardan en %APPDATA%\Pantalla Espejo\
 * Pantalla Espejo.ini (no junto al .exe: con el .exe único la carpeta es
 * temporal y nueva en cada ejecución, así que ahí nada se guardaba de una
 * vez a otra). Mismo formato que la 1.x, así que los ajustes guardados
 * se conservan al pasar a la 2.0. Si existe un .ini viejo (junto al
 * .exe, o en %APPDATA%\PantallaEspejo-POCOF6Pro\), se migra solo a la
 * carpeta nueva.
 *
 * Al iniciar el espejo, la ventana de configuración se cierra y queda un
 * icono en la bandeja del sistema (junto al reloj). Con el botón derecho
 * sobre ese icono sale el mismo menú de la ventana (Vídeo, Audio,
 * Ventana, Conexión, Control, Grabar, Iniciar/Detener, Salir), así que
 * las opciones se pueden cambiar sin abrir la ventana. Cuando el espejo
 * se cierra, la ventana de configuración vuelve a aparecer.
 *
 * El menú también vivirá DENTRO de la ventana del espejo (en la ventana
 * SDL del cliente, como en la 1.2 vivía dentro de la ventana de scrcpy);
 * esa parte aún está pendiente en la 2.0. Por ahora el menú está en esta
 * ventana y en el icono de la bandeja.
 *
 * El título de la ventana muestra el modelo del dispositivo conectado:
 * "Pantalla Espejo - POCO 23113RKC6G". El dispositivo se detecta
 * ejecutando el cliente con --list-devices (sin adb.exe).
 *
 * La conexión WiFi y la grabación MP4 aún están pendientes en el
 * cliente 2.0: si se eligen, el configurador pasa los argumentos
 * (--wifi/--record) y avisa en el registro que por ahora el espejo
 * usará USB y no grabará, hasta que lleguen esas partes.
 *
 * Compilar (MinGW-w64 / llvm-mingw), desde la carpeta launcher/:
 *   x86_64-w64-mingw32-windres app.rc -O coff -o app.res
 *   x86_64-w64-mingw32-gcc -O2 -s -mwindows -o "Pantalla Espejo-config.exe" PantallaEspejo.c app.res
 *
 * Acentos: el código fuente está en UTF-8, pero las APIs ANSI de Windows
 * esperan Windows-1252 (el español de Windows); si los literales llevaran
 * los acentos en UTF-8, saldrían como "VÃ­deo". Por eso los acentos dentro
 * de los literales van como escapes \xNN con el byte Windows-1252
 * (por ejemplo "V\xEDdeo"). Los comentarios sí pueden llevar acentos.
 * (clang no acepta -fexec-charset=windows-1252, por eso se hace así.)
 *
 * Icono: launcher/app.rc referencia ../assets/PantallaEspejo.ico.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>

#define APP_NAME "Pantalla Espejo"
#define APP_TITLE "Pantalla Espejo"
#define INI_NAME "Pantalla Espejo.ini"

#define WM_APP_LOG   (WM_APP + 1)
#define WM_APP_EXIT  (WM_APP + 2)
#define WM_APP_DEV   (WM_APP + 3)
#define WM_APP_TRAY  (WM_APP + 4)

/* Menu IDs */
enum {
    ID_START = 1001, ID_STOP, ID_EXIT, ID_AUTOSTART,
    ID_RES_1080 = 1100, ID_RES_720, ID_RES_1440,
    ID_FPS_60 = 1120, ID_FPS_30,
    ID_CODEC_H264 = 1140, ID_CODEC_H265,
    ID_BITRATE_8 = 1160, ID_BITRATE_12, ID_BITRATE_16,
    ID_AUDIO_MIRROR = 1200, ID_AUDIO_DUP, ID_AUDIO_NONE,
    ID_ACODEC_OPUS = 1220, ID_ACODEC_AAC,
    ID_FULLSCREEN = 1300, ID_ALWAYSONTOP, ID_BORDERLESS,
    ID_TURNSCREENOFF, ID_STAYAWAKE,
    ID_CONN_USB = 1400, ID_CONN_WIFI, ID_CONN_WIFI_IP, ID_CONN_FIND,
    ID_READONLY = 1500,
    ID_RECORD = 1600,
    ID_SHORTCUTS = 1700, ID_ABOUT, ID_SHOW_CONFIG = 1800
};

/* Control IDs */
enum {
    IDC_BTN_START = 2001, IDC_BTN_STOP, IDC_LOG = 2003,
    IDC_STATUS = 2004, IDC_SUMMARY = 2005
};

typedef struct {
    int resolution;      /* 1080, 720, 1440 */
    int fps;             /* 60, 30 */
    int codec_h265;      /* 0 = H.264, 1 = H.265 */
    int bitrate;         /* 8, 12, 16 (Mbps) */
    int audio_mode;      /* 0 = espejo a PC, 1 = tambien en telefono, 2 = sin audio */
    int audio_aac;       /* 0 = Opus, 1 = AAC */
    int fullscreen;
    int always_on_top;
    int borderless;
    int turn_screen_off;
    int stay_awake;      /* default 1 */
    int conn_wifi;       /* 0 = USB, 1 = WiFi */
    char wifi_ip[64];
    int readonly;
    int record;
    int autostart;       /* 1 = iniciar el espejo solo al abrir la app */
    int configured;      /* 1 = el usuario ya configuró una vez */
} Settings;

static Settings g_s;
static char g_exe_dir[MAX_PATH];
static char g_ini_path[MAX_PATH];
static char g_client_path[MAX_PATH]; /* "Pantalla Espejo.exe" (cliente 2.0) */
static HWND g_hwnd, g_hLog, g_hStatus, g_hSummary, g_hBtnStart, g_hBtnStop;
static HMENU g_hMenu, g_hTrayMenu;
static HFONT g_hFontTitle, g_hFont;
static NOTIFYICONDATAA g_nid;
static int g_tray_added;
static PROCESS_INFORMATION g_pi;
static HANDLE g_hPipeRead, g_hPipeWrite, g_hReaderThread, g_hWaitThread;
static int g_running;
static char g_device_name[128];    /* p. ej. "POCO 23113RKC6G" */
static char g_device_serial[64];

/* Registro de diagnóstico en %TEMP%\Pantalla Espejo-debug.log.
   Si la app no abre, ese archivo dice hasta dónde llegó. */
static void debug_log(const char *fmt, ...) {
    char path[MAX_PATH];
    char buf[1024];
    va_list ap;
    HANDLE h;
    DWORD written = 0;
    if (GetTempPathA(sizeof(path), path) == 0) return;
    if (strlen(path) + 64 >= sizeof(path)) return;
    strcat(path, "Pantalla Espejo-debug.log");
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    h = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    WriteFile(h, buf, (DWORD) strlen(buf), &written, NULL);
    WriteFile(h, "\r\n", 2, &written, NULL);
    CloseHandle(h);
}

/* ---------------- settings ---------------- */

static void settings_defaults(void) {
    memset(&g_s, 0, sizeof(g_s));
    g_s.resolution = 1080;
    g_s.fps = 60;
    g_s.codec_h265 = 0;
    g_s.bitrate = 12;
    g_s.audio_mode = 0;
    g_s.audio_aac = 0;
    g_s.stay_awake = 1;
    g_s.wifi_ip[0] = '\0';
}

static void settings_load(void) {
    settings_defaults();
    g_s.resolution = GetPrivateProfileIntA("PantallaEspejo", "Resolution", g_s.resolution, g_ini_path);
    g_s.fps = GetPrivateProfileIntA("PantallaEspejo", "Fps", g_s.fps, g_ini_path);
    g_s.codec_h265 = GetPrivateProfileIntA("PantallaEspejo", "H265", g_s.codec_h265, g_ini_path);
    g_s.bitrate = GetPrivateProfileIntA("PantallaEspejo", "Bitrate", g_s.bitrate, g_ini_path);
    g_s.audio_mode = GetPrivateProfileIntA("PantallaEspejo", "AudioMode", g_s.audio_mode, g_ini_path);
    g_s.audio_aac = GetPrivateProfileIntA("PantallaEspejo", "AudioAAC", g_s.audio_aac, g_ini_path);
    g_s.fullscreen = GetPrivateProfileIntA("PantallaEspejo", "Fullscreen", 0, g_ini_path);
    g_s.always_on_top = GetPrivateProfileIntA("PantallaEspejo", "AlwaysOnTop", 0, g_ini_path);
    g_s.borderless = GetPrivateProfileIntA("PantallaEspejo", "Borderless", 0, g_ini_path);
    g_s.turn_screen_off = GetPrivateProfileIntA("PantallaEspejo", "TurnScreenOff", 0, g_ini_path);
    g_s.stay_awake = GetPrivateProfileIntA("PantallaEspejo", "StayAwake", 1, g_ini_path);
    g_s.conn_wifi = GetPrivateProfileIntA("PantallaEspejo", "Wifi", 0, g_ini_path);
    GetPrivateProfileStringA("PantallaEspejo", "WifiIp", "", g_s.wifi_ip, sizeof(g_s.wifi_ip), g_ini_path);
    g_s.readonly = GetPrivateProfileIntA("PantallaEspejo", "ReadOnly", 0, g_ini_path);
    g_s.record = GetPrivateProfileIntA("PantallaEspejo", "Record", 0, g_ini_path);
    g_s.autostart = GetPrivateProfileIntA("PantallaEspejo", "AutoStart", 0, g_ini_path);
    g_s.configured = GetPrivateProfileIntA("PantallaEspejo", "Configured", 0, g_ini_path);
    if (g_s.resolution != 1080 && g_s.resolution != 720 && g_s.resolution != 1440) g_s.resolution = 1080;
    if (g_s.fps != 60 && g_s.fps != 30) g_s.fps = 60;
    if (g_s.bitrate != 8 && g_s.bitrate != 12 && g_s.bitrate != 16) g_s.bitrate = 12;
    if (g_s.audio_mode < 0 || g_s.audio_mode > 2) g_s.audio_mode = 0;
}

static void settings_save(void) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%d", g_s.resolution);
    WritePrivateProfileStringA("PantallaEspejo", "Resolution", buf, g_ini_path);
    snprintf(buf, sizeof(buf), "%d", g_s.fps);
    WritePrivateProfileStringA("PantallaEspejo", "Fps", buf, g_ini_path);
    snprintf(buf, sizeof(buf), "%d", g_s.codec_h265);
    WritePrivateProfileStringA("PantallaEspejo", "H265", buf, g_ini_path);
    snprintf(buf, sizeof(buf), "%d", g_s.bitrate);
    WritePrivateProfileStringA("PantallaEspejo", "Bitrate", buf, g_ini_path);
    snprintf(buf, sizeof(buf), "%d", g_s.audio_mode);
    WritePrivateProfileStringA("PantallaEspejo", "AudioMode", buf, g_ini_path);
    snprintf(buf, sizeof(buf), "%d", g_s.audio_aac);
    WritePrivateProfileStringA("PantallaEspejo", "AudioAAC", buf, g_ini_path);
    snprintf(buf, sizeof(buf), "%d", g_s.fullscreen);
    WritePrivateProfileStringA("PantallaEspejo", "Fullscreen", buf, g_ini_path);
    snprintf(buf, sizeof(buf), "%d", g_s.always_on_top);
    WritePrivateProfileStringA("PantallaEspejo", "AlwaysOnTop", buf, g_ini_path);
    snprintf(buf, sizeof(buf), "%d", g_s.borderless);
    WritePrivateProfileStringA("PantallaEspejo", "Borderless", buf, g_ini_path);
    snprintf(buf, sizeof(buf), "%d", g_s.turn_screen_off);
    WritePrivateProfileStringA("PantallaEspejo", "TurnScreenOff", buf, g_ini_path);
    snprintf(buf, sizeof(buf), "%d", g_s.stay_awake);
    WritePrivateProfileStringA("PantallaEspejo", "StayAwake", buf, g_ini_path);
    snprintf(buf, sizeof(buf), "%d", g_s.conn_wifi);
    WritePrivateProfileStringA("PantallaEspejo", "Wifi", buf, g_ini_path);
    WritePrivateProfileStringA("PantallaEspejo", "WifiIp", g_s.wifi_ip, g_ini_path);
    snprintf(buf, sizeof(buf), "%d", g_s.readonly);
    WritePrivateProfileStringA("PantallaEspejo", "ReadOnly", buf, g_ini_path);
    snprintf(buf, sizeof(buf), "%d", g_s.record);
    WritePrivateProfileStringA("PantallaEspejo", "Record", buf, g_ini_path);
    snprintf(buf, sizeof(buf), "%d", g_s.autostart);
    WritePrivateProfileStringA("PantallaEspejo", "AutoStart", buf, g_ini_path);
    snprintf(buf, sizeof(buf), "%d", g_s.configured);
    WritePrivateProfileStringA("PantallaEspejo", "Configured", buf, g_ini_path);
}

static int res_max_size(void) {
    /* POCO F6 Pro: pantalla nativa 1440x3200. El lado corto a 1080p
       es --max-size=2400; a 720p, 1600; nativa, 3200. */
    if (g_s.resolution == 720) return 1600;
    if (g_s.resolution == 1440) return 3200;
    return 2400;
}

/* ---------------- log ---------------- */

static void log_append(const char *text) {
    int len;
    if (!g_hLog) return;
    len = GetWindowTextLengthA(g_hLog);
    if (len > 30000) {
        SetWindowTextA(g_hLog, "");
        len = 0;
    }
    SendMessageA(g_hLog, EM_SETSEL, (WPARAM) len, (LPARAM) len);
    SendMessageA(g_hLog, EM_REPLACESEL, FALSE, (LPARAM) text);
    SendMessageA(g_hLog, EM_SCROLLCARET, 0, 0);
}

static void log_line(const char *text) {
    char buf[2048];
    snprintf(buf, sizeof(buf), "%s\r\n", text);
    log_append(buf);
}

/* ---------------- menu ---------------- */

static HMENU find_menu_with_item(HMENU menu, UINT id) {
    int i, n;
    MENUITEMINFOA mii;
    if (!menu) return NULL;
    n = GetMenuItemCount(menu);
    for (i = 0; i < n; i++) {
        memset(&mii, 0, sizeof(mii));
        mii.cbSize = sizeof(mii);
        mii.fMask = MIIM_ID | MIIM_SUBMENU;
        if (!GetMenuItemInfoA(menu, i, TRUE, &mii)) continue;
        if (mii.wID == id) return menu;
        if (mii.hSubMenu) {
            HMENU found = find_menu_with_item(mii.hSubMenu, id);
            if (found) return found;
        }
    }
    return NULL;
}

/* Las opciones viven en submenús (Vídeo, Audio...), así que la marca hay
   que buscarla en el submenú que la contiene, en la barra, en la bandeja
   y en la barra del espejo. */
static void check_menu(int id, int checked) {
    HMENU m = find_menu_with_item(g_hMenu, id);
    if (m) CheckMenuItem(m, id, MF_BYCOMMAND | (checked ? MF_CHECKED : MF_UNCHECKED));
    m = find_menu_with_item(g_hTrayMenu, id);
    if (m) CheckMenuItem(m, id, MF_BYCOMMAND | (checked ? MF_CHECKED : MF_UNCHECKED));
}

static void enable_menu(int id, int enabled) {
    HMENU m = find_menu_with_item(g_hMenu, id);
    if (m) EnableMenuItem(m, id, MF_BYCOMMAND | (enabled ? MF_ENABLED : MF_GRAYED));
    m = find_menu_with_item(g_hTrayMenu, id);
    if (m) EnableMenuItem(m, id, MF_BYCOMMAND | (enabled ? MF_ENABLED : MF_GRAYED));
}

static void sync_menu(void) {
    check_menu(ID_RES_1080, g_s.resolution == 1080);
    check_menu(ID_RES_720, g_s.resolution == 720);
    check_menu(ID_RES_1440, g_s.resolution == 1440);
    check_menu(ID_FPS_60, g_s.fps == 60);
    check_menu(ID_FPS_30, g_s.fps == 30);
    check_menu(ID_CODEC_H264, !g_s.codec_h265);
    check_menu(ID_CODEC_H265, g_s.codec_h265);
    check_menu(ID_BITRATE_8, g_s.bitrate == 8);
    check_menu(ID_BITRATE_12, g_s.bitrate == 12);
    check_menu(ID_BITRATE_16, g_s.bitrate == 16);
    check_menu(ID_AUDIO_MIRROR, g_s.audio_mode == 0);
    check_menu(ID_AUDIO_DUP, g_s.audio_mode == 1);
    check_menu(ID_AUDIO_NONE, g_s.audio_mode == 2);
    check_menu(ID_ACODEC_OPUS, !g_s.audio_aac);
    check_menu(ID_ACODEC_AAC, g_s.audio_aac);
    check_menu(ID_FULLSCREEN, g_s.fullscreen);
    check_menu(ID_ALWAYSONTOP, g_s.always_on_top);
    check_menu(ID_BORDERLESS, g_s.borderless);
    check_menu(ID_TURNSCREENOFF, g_s.turn_screen_off);
    check_menu(ID_STAYAWAKE, g_s.stay_awake);
    check_menu(ID_CONN_USB, !g_s.conn_wifi);
    check_menu(ID_CONN_WIFI, g_s.conn_wifi);
    check_menu(ID_READONLY, g_s.readonly);
    check_menu(ID_RECORD, g_s.record);
    enable_menu(ID_START, !g_running);
    enable_menu(ID_STOP, g_running);
    check_menu(ID_AUTOSTART, g_s.autostart);
    enable_menu(ID_CONN_WIFI_IP, g_s.conn_wifi);
    EnableWindow(g_hBtnStart, !g_running);
    EnableWindow(g_hBtnStop, g_running);
}

/* Título de la ventana (y del icono de la bandeja): con el modelo del
   dispositivo conectado, o solo "Pantalla Espejo" si no hay ninguno. */
static void update_window_title(void) {
    char title[256];
    if (g_device_name[0]) {
        snprintf(title, sizeof(title), "Pantalla Espejo - %s", g_device_name);
    } else {
        snprintf(title, sizeof(title), "Pantalla Espejo");
    }
    if (g_hwnd) SetWindowTextA(g_hwnd, title);
    if (g_tray_added) {
        snprintf(g_nid.szTip, sizeof(g_nid.szTip), "%s", title);
        Shell_NotifyIconA(NIM_MODIFY, &g_nid);
    }
}

static void update_summary(void) {
    char buf[512];
    const char *audio =
        g_s.audio_mode == 0 ? "Audio espejo a PC" :
        g_s.audio_mode == 1 ? "Audio tambi\351n en el tel\351fono" : "Sin audio";
    snprintf(buf, sizeof(buf),
             "Ajustes: %dp \267 %d fps \267 %s \267 %d Mbps \267 %s (%s) \267 %s%s",
             g_s.resolution, g_s.fps,
             g_s.codec_h265 ? "H.265" : "H.264",
             g_s.bitrate, audio,
             g_s.audio_aac ? "AAC" : "Opus",
             g_s.conn_wifi ? "WiFi" : "USB",
             g_s.record ? " \267 Grabando" : "");
    SetWindowTextA(g_hSummary, buf);
}

/* ---------------- input dialog (IP WiFi) ---------------- */

static HWND g_dlgEdit;
static char g_dlgResult[128];
static int g_dlgOk;

static LRESULT CALLBACK DlgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    (void) lp;
    switch (msg) {
    case WM_CREATE: {
        CreateWindowExA(0, "STATIC", "IP del POCO F6 Pro (ejemplo: 192.168.1.25):",
                        WS_CHILD | WS_VISIBLE, 12, 12, 360, 16, hwnd, NULL,
                        GetModuleHandle(NULL), NULL);
        g_dlgEdit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", g_s.wifi_ip,
                        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                        12, 34, 360, 24, hwnd, NULL, GetModuleHandle(NULL), NULL);
        CreateWindowExA(0, "BUTTON", "Aceptar", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                        216, 70, 76, 26, hwnd, (HMENU) 1, GetModuleHandle(NULL), NULL);
        CreateWindowExA(0, "BUTTON", "Cancelar", WS_CHILD | WS_VISIBLE,
                        300, 70, 76, 26, hwnd, (HMENU) 2, GetModuleHandle(NULL), NULL);
        SetFocus(g_dlgEdit);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == 1) {
            GetWindowTextA(g_dlgEdit, g_dlgResult, sizeof(g_dlgResult));
            g_dlgOk = 1;
            DestroyWindow(hwnd);
        } else if (LOWORD(wp) == 2) {
            g_dlgOk = 0;
            DestroyWindow(hwnd);
        }
        return 0;
    case WM_CLOSE:
        g_dlgOk = 0;
        DestroyWindow(hwnd);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static int ask_wifi_ip(HWND parent) {
    WNDCLASSA wc;
    HWND dlg;
    MSG msg;
    RECT pr;
    int x, y;

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = DlgProc;
    wc.hInstance = GetModuleHandle(NULL);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH) (COLOR_WINDOW + 1);
    wc.lpszClassName = "PantallaEspejoWifiDlg";
    RegisterClassA(&wc);

    GetWindowRect(parent, &pr);
    x = pr.left + (pr.right - pr.left - 400) / 2;
    y = pr.top + (pr.bottom - pr.top - 140) / 2;
    g_dlgOk = 0;
    g_dlgResult[0] = '\0';
    dlg = CreateWindowExA(WS_EX_DLGMODALFRAME, "PantallaEspejoWifiDlg", "Conexion WiFi",
                          WS_POPUP | WS_CAPTION | WS_SYSMENU,
                          x, y, 400, 140, parent, NULL, GetModuleHandle(NULL), NULL);
    if (!dlg) return 0;
    ShowWindow(dlg, SW_SHOW);
    EnableWindow(parent, FALSE);
    while (IsWindow(dlg)) {
        if (GetMessageA(&msg, NULL, 0, 0) <= 0) break;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    EnableWindow(parent, TRUE);
    SetFocus(parent);
    UnregisterClassA("PantallaEspejoWifiDlg", GetModuleHandle(NULL));
    return g_dlgOk;
}

/* ---------------- bandeja del sistema ---------------- */

static void tray_add(void) {
    if (g_tray_added) return;
    memset(&g_nid, 0, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP_TRAY;
    g_nid.hIcon = LoadIconA(GetModuleHandle(NULL), MAKEINTRESOURCEA(1));
    if (!g_nid.hIcon) g_nid.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    snprintf(g_nid.szTip, sizeof(g_nid.szTip), "%s", APP_TITLE);
    if (Shell_NotifyIconA(NIM_ADD, &g_nid)) {
        g_tray_added = 1;
    }
}

static void tray_remove(void) {
    if (!g_tray_added) return;
    Shell_NotifyIconA(NIM_DELETE, &g_nid);
    g_tray_added = 0;
}

/* Los submenús se construyen igual para la barra de la ventana y para el
   menú del icono de la bandeja, así que comparten estos constructores. */
static HMENU build_file_menu(void) {
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, ID_START, "Iniciar espejo");
    AppendMenuA(m, MF_STRING, ID_STOP, "Detener espejo");
    AppendMenuA(m, MF_STRING, ID_AUTOSTART, "Iniciar espejo autom\341ticamente al abrir");
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING, ID_EXIT, "Salir");
    return m;
}

static HMENU build_video_menu(void) {
    HMENU m = CreatePopupMenu();
    HMENU sub = CreatePopupMenu();
    AppendMenuA(sub, MF_STRING, ID_RES_1080, "1080p (recomendado)");
    AppendMenuA(sub, MF_STRING, ID_RES_720, "720p");
    AppendMenuA(sub, MF_STRING, ID_RES_1440, "1440p (nativa)");
    AppendMenuA(m, MF_POPUP, (UINT_PTR) sub, "Resoluci\363n");
    sub = CreatePopupMenu();
    AppendMenuA(sub, MF_STRING, ID_FPS_60, "60 fps");
    AppendMenuA(sub, MF_STRING, ID_FPS_30, "30 fps");
    AppendMenuA(m, MF_POPUP, (UINT_PTR) sub, "Fotogramas por segundo");
    sub = CreatePopupMenu();
    AppendMenuA(sub, MF_STRING, ID_CODEC_H264, "H.264 (menor latencia)");
    AppendMenuA(sub, MF_STRING, ID_CODEC_H265, "H.265 (mas calidad por bit)");
    AppendMenuA(m, MF_POPUP, (UINT_PTR) sub, "C\363dec de v\355deo");
    sub = CreatePopupMenu();
    AppendMenuA(sub, MF_STRING, ID_BITRATE_8, "8 Mbps");
    AppendMenuA(sub, MF_STRING, ID_BITRATE_12, "12 Mbps (recomendado)");
    AppendMenuA(sub, MF_STRING, ID_BITRATE_16, "16 Mbps");
    AppendMenuA(m, MF_POPUP, (UINT_PTR) sub, "Bitrate de v\355deo");
    return m;
}

static HMENU build_audio_menu(void) {
    HMENU m = CreatePopupMenu();
    HMENU sub = CreatePopupMenu();
    AppendMenuA(sub, MF_STRING, ID_AUDIO_MIRROR, "Espejo a la PC (recomendado)");
    AppendMenuA(sub, MF_STRING, ID_AUDIO_DUP, "Tambi\351n en el tel\351fono");
    AppendMenuA(sub, MF_STRING, ID_AUDIO_NONE, "Sin audio");
    AppendMenuA(m, MF_POPUP, (UINT_PTR) sub, "Modo de audio");
    sub = CreatePopupMenu();
    AppendMenuA(sub, MF_STRING, ID_ACODEC_OPUS, "Opus");
    AppendMenuA(sub, MF_STRING, ID_ACODEC_AAC, "AAC");
    AppendMenuA(m, MF_POPUP, (UINT_PTR) sub, "C\363dec de audio");
    return m;
}

static HMENU build_window_menu(void) {
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, ID_FULLSCREEN, "Pantalla completa");
    AppendMenuA(m, MF_STRING, ID_ALWAYSONTOP, "Siempre encima");
    AppendMenuA(m, MF_STRING, ID_BORDERLESS, "Sin bordes");
    AppendMenuA(m, MF_STRING, ID_TURNSCREENOFF, "Apagar pantalla del tel\351fono");
    AppendMenuA(m, MF_STRING, ID_STAYAWAKE, "Mantener despierto");
    return m;
}

static HMENU build_conn_menu(void) {
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, ID_CONN_USB, "Por USB (recomendado)");
    AppendMenuA(m, MF_STRING, ID_CONN_WIFI, "Por WiFi (TCP/IP)");
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING, ID_CONN_WIFI_IP, "Configurar IP WiFi...");
    AppendMenuA(m, MF_STRING, ID_CONN_FIND, "Buscar dispositivo");
    return m;
}

static HMENU build_control_menu(void) {
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, ID_READONLY, "Solo lectura (sin control)");
    return m;
}

static HMENU build_record_menu(void) {
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, ID_RECORD, "Grabar sesi\363n en MP4");
    return m;
}

/* Menú del icono de la bandeja: el mismo menú de la ventana, para cambiar
   las opciones mientras el espejo corre sin tener que abrir la ventana. */
static HMENU build_tray_menu(void) {
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, ID_SHOW_CONFIG, "Mostrar configuraci\363n");
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_POPUP, (UINT_PTR) build_video_menu(), "V\355deo");
    AppendMenuA(m, MF_POPUP, (UINT_PTR) build_audio_menu(), "Audio");
    AppendMenuA(m, MF_POPUP, (UINT_PTR) build_window_menu(), "Ventana");
    AppendMenuA(m, MF_POPUP, (UINT_PTR) build_conn_menu(), "Conexi\363n");
    AppendMenuA(m, MF_POPUP, (UINT_PTR) build_control_menu(), "Control");
    AppendMenuA(m, MF_POPUP, (UINT_PTR) build_record_menu(), "Grabar");
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING, ID_START, "Iniciar espejo");
    AppendMenuA(m, MF_STRING, ID_STOP, "Detener espejo");
    AppendMenuA(m, MF_STRING, ID_AUTOSTART, "Iniciar espejo autom\341ticamente al abrir");
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING, ID_EXIT, "Salir");
    return m;
}

static void show_config_window(void) {
    ShowWindow(g_hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(g_hwnd);
}

/* ---------------- proceso del espejo (cliente 2.0) ---------------- */

static DWORD WINAPI LogReaderThread(LPVOID param) {
    char buf[1024];
    DWORD n;
    (void) param;
    while (ReadFile(g_hPipeRead, buf, sizeof(buf) - 1, &n, NULL) && n > 0) {
        char *copy;
        buf[n] = '\0';
        copy = (char *) malloc(n + 1);
        if (!copy) break;
        memcpy(copy, buf, n + 1);
        PostMessageA(g_hwnd, WM_APP_LOG, 0, (LPARAM) copy);
    }
    return 0;
}

static DWORD WINAPI WaitThread(LPVOID param) {
    DWORD code = 0;
    (void) param;
    WaitForSingleObject(g_pi.hProcess, INFINITE);
    GetExitCodeProcess(g_pi.hProcess, &code);
    PostMessageA(g_hwnd, WM_APP_EXIT, 0, (LPARAM) code);
    return 0;
}

/* Línea de comandos del cliente 2.0 (ver client/src/main.c: parse_args).
   Ojo: los argumentos van separados por espacio ("--max-size 2400"),
   no con "="; el cliente no acepta la forma "--max-size=2400". */
static void build_cmdline(char *cmdline, size_t size) {
    int off = 0;

    off += snprintf(cmdline + off, size - off, "\"%s\"", g_client_path);
    off += snprintf(cmdline + off, size - off, " --video-codec %s", g_s.codec_h265 ? "h265" : "h264");
    off += snprintf(cmdline + off, size - off, " --max-size %d", res_max_size());
    off += snprintf(cmdline + off, size - off, " --max-fps %d", g_s.fps);
    off += snprintf(cmdline + off, size - off, " --video-bit-rate %d", g_s.bitrate * 1000000);
    off += snprintf(cmdline + off, size - off, " --audio-mode %s",
                    g_s.audio_mode == 0 ? "mirror" : g_s.audio_mode == 1 ? "dup" : "none");
    off += snprintf(cmdline + off, size - off, " --audio-codec %s", g_s.audio_aac ? "aac" : "opus");
    if (g_s.stay_awake) {
        off += snprintf(cmdline + off, size - off, " --stay-awake");
    } else {
        off += snprintf(cmdline + off, size - off, " --no-stay-awake");
    }
    if (g_s.turn_screen_off) off += snprintf(cmdline + off, size - off, " --turn-screen-off");
    if (g_s.fullscreen) off += snprintf(cmdline + off, size - off, " --fullscreen");
    if (g_s.always_on_top) off += snprintf(cmdline + off, size - off, " --always-on-top");
    if (g_s.borderless) off += snprintf(cmdline + off, size - off, " --borderless");
    if (g_s.readonly) off += snprintf(cmdline + off, size - off, " --read-only");
    if (g_s.conn_wifi) {
        off += snprintf(cmdline + off, size - off, " --wifi");
        if (g_s.wifi_ip[0]) {
            off += snprintf(cmdline + off, size - off, " --wifi-ip %s", g_s.wifi_ip);
        }
    }
    if (g_s.record) off += snprintf(cmdline + off, size - off, " --record");
}

static void stop_mirror(void) {
    if (!g_running) return;
    TerminateProcess(g_pi.hProcess, 0);
    /* The wait thread reports WM_APP_EXIT; the pipe reader ends when
       the handles close in on_mirror_exit(). */
}

static void on_mirror_exit(DWORD code) {
    char buf[256];
    if (g_hPipeWrite) { CloseHandle(g_hPipeWrite); g_hPipeWrite = NULL; }
    if (g_hPipeRead) { CloseHandle(g_hPipeRead); g_hPipeRead = NULL; }
    if (g_pi.hProcess) { CloseHandle(g_pi.hProcess); g_pi.hProcess = NULL; }
    if (g_pi.hThread) { CloseHandle(g_pi.hThread); g_pi.hThread = NULL; }
    g_running = 0;
    tray_remove();
    snprintf(buf, sizeof(buf), "Espejo detenido (codigo %lu).", (unsigned long) code);
    log_line(buf);
    if (code != 0) {
        snprintf(buf, sizeof(buf),
                 "El espejo termino con codigo %lu.\n\nRevisa que el POCO F6 Pro este "
                 "conectado, con la depuracion USB activada y la pantalla desbloqueada.",
                 (unsigned long) code);
        MessageBoxA(g_hwnd, buf, APP_TITLE, MB_OK | MB_ICONWARNING);
    }
    SetWindowTextA(g_hStatus, "Dispositivo: listo para iniciar.");
    sync_menu();
    /* El espejo se cerró: la ventana de configuración vuelve a aparecer. */
    show_config_window();
}

static void start_mirror(void) {
    char cmdline[4096];
    char buf[512];
    SECURITY_ATTRIBUTES sa;
    STARTUPINFOA si;

    if (g_running) return;
    if (GetFileAttributesA(g_client_path) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxA(g_hwnd,
                    "No encontre \"Pantalla Espejo.exe\" junto a esta app.\n\n"
                    "Descomprime el ZIP completo en una carpeta y ejecuta\n"
                    "Pantalla Espejo.exe desde ahi.",
                    APP_TITLE, MB_OK | MB_ICONERROR);
        return;
    }
    if (g_s.conn_wifi && g_s.wifi_ip[0] == '\0') {
        if (!ask_wifi_ip(g_hwnd)) return;
        snprintf(g_s.wifi_ip, sizeof(g_s.wifi_ip), "%s", g_dlgResult);
        if (g_s.wifi_ip[0] == '\0') return;
        settings_save();
    }

    build_cmdline(cmdline, sizeof(cmdline));

    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    if (!CreatePipe(&g_hPipeRead, &g_hPipeWrite, &sa, 0)) {
        MessageBoxA(g_hwnd, "No pude crear el canal de registro.", APP_TITLE, MB_OK | MB_ICONERROR);
        return;
    }
    SetHandleInformation(g_hPipeRead, HANDLE_FLAG_INHERIT, 0);

    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = g_hPipeWrite;
    si.hStdError = g_hPipeWrite;
    si.hStdInput = NULL;
    memset(&g_pi, 0, sizeof(g_pi));

    log_line("Iniciando espejo...");
    debug_log("APP: iniciando cliente 2.0: %s", cmdline);
    /* WiFi y grabación ya funcionan en el cliente 2.0 (M6). */
    if (g_s.conn_wifi) {
        log_line("WiFi: conectando al teléfono por TCP (puerto 5555).");
    }
    if (g_s.record) {
        log_line("Grabando la sesión en MP4 (carpeta Vídeos).");
    }
    if (!CreateProcessA(NULL, cmdline, NULL, NULL, TRUE, CREATE_NO_WINDOW,
                        NULL, g_exe_dir, &si, &g_pi)) {
        snprintf(buf, sizeof(buf), "No pude iniciar el espejo (codigo %lu).",
                 (unsigned long) GetLastError());
        log_line(buf);
        MessageBoxA(g_hwnd, buf, APP_TITLE, MB_OK | MB_ICONERROR);
        CloseHandle(g_hPipeRead);
        CloseHandle(g_hPipeWrite);
        g_hPipeRead = g_hPipeWrite = NULL;
        return;
    }
    /* The parent keeps only the read end; EOF arrives when the client exits. */
    CloseHandle(g_hPipeWrite);
    g_hPipeWrite = NULL;

    g_running = 1;
    g_hReaderThread = CreateThread(NULL, 0, LogReaderThread, NULL, 0, NULL);
    g_hWaitThread = CreateThread(NULL, 0, WaitThread, NULL, 0, NULL);
    SetWindowTextA(g_hStatus, "Dispositivo: espejo en marcha.");
    /* La ventana de configuración se cierra y queda el icono en la
       bandeja del sistema; solo queda abierta la ventana del espejo. */
    ShowWindow(g_hwnd, SW_HIDE);
    tray_add();
    update_window_title();
    log_line("Espejo en marcha. El men\372 est\341 en el icono de la bandeja (clic derecho); el men\372 dentro de la ventana del espejo llega en la 2.0.");
    sync_menu();
}

/* ---------------- device check (sin adb.exe) ---------------- */

/* Ejecuta el cliente 2.0 con <args> y guarda su salida en out.
   Devuelve 1 si arrancó. */
static int run_capture(const char *args, char *out, size_t size) {
    char cmdline[1024];
    SECURITY_ATTRIBUTES sa;
    HANDLE hRead, hWrite;
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    DWORD n = 0, r = 0;

    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return 0;
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);
    snprintf(cmdline, sizeof(cmdline), "\"%s\" %s", g_client_path, args);
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;
    si.hStdInput = NULL;
    memset(&pi, 0, sizeof(pi));
    if (!CreateProcessA(NULL, cmdline, NULL, NULL, TRUE, CREATE_NO_WINDOW,
                        NULL, g_exe_dir, &si, &pi)) {
        CloseHandle(hRead);
        CloseHandle(hWrite);
        return 0;
    }
    CloseHandle(hWrite);
    while (n < size - 1 && ReadFile(hRead, out + n, (DWORD) (size - 1 - n), &r, NULL) && r > 0) {
        n += r;
    }
    out[n] = '\0';
    CloseHandle(hRead);
    WaitForSingleObject(pi.hProcess, INFINITE);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return 1;
}

/* Detecta el dispositivo con el cliente 2.0 (--list-devices imprime una
   línea por dispositivo: "serial marca modelo"). */
static DWORD WINAPI DevCheckThread(LPVOID param) {
    char out[2048];
    (void) param;

    if (!run_capture("--list-devices", out, sizeof(out))) return 0;
    {
        /* Primera línea con contenido: "serial marca modelo". */
        char *line = strtok(out, "\r\n");
        while (line) {
            char serial[128], brand[64], model[64];
            serial[0] = brand[0] = model[0] = '\0';
            if (sscanf(line, "%127s %63s %63[^\r\n]", serial, brand, model) >= 1 &&
                strcmp(serial, "Sin") != 0) {
                char status[512];
                snprintf(g_device_serial, sizeof(g_device_serial), "%s", serial);
                if (brand[0] && model[0]) {
                    snprintf(g_device_name, sizeof(g_device_name), "%s %s", brand, model);
                    snprintf(status, sizeof(status), "Dispositivo: %s (%s) conectado.",
                             g_device_name, serial);
                } else {
                    g_device_name[0] = '\0';
                    snprintf(status, sizeof(status), "Dispositivo: %s conectado.", serial);
                }
                {
                    char *msg = (char *) malloc(strlen(status) + 1);
                    if (msg) {
                        strcpy(msg, status);
                        PostMessageA(g_hwnd, WM_APP_DEV, 0, (LPARAM) msg);
                    }
                }
                return 0;
            }
            line = strtok(NULL, "\r\n");
        }
    }
    {
        const char *t = "Dispositivo: sin detectar. Conecta el POCO F6 Pro por USB y activa la depuracion USB.";
        char *msg = (char *) malloc(strlen(t) + 1);
        g_device_name[0] = '\0';
        g_device_serial[0] = '\0';
        if (msg) {
            strcpy(msg, t);
            PostMessageA(g_hwnd, WM_APP_DEV, 0, (LPARAM) msg);
        }
    }
    return 0;
}

/* ---------------- menu building ---------------- */

static HMENU build_menu(void) {
    HMENU menu = CreateMenu();
    HMENU m;

    AppendMenuA(menu, MF_POPUP, (UINT_PTR) build_file_menu(), "Archivo");
    AppendMenuA(menu, MF_POPUP, (UINT_PTR) build_video_menu(), "V\355deo");
    AppendMenuA(menu, MF_POPUP, (UINT_PTR) build_audio_menu(), "Audio");
    AppendMenuA(menu, MF_POPUP, (UINT_PTR) build_window_menu(), "Ventana");
    AppendMenuA(menu, MF_POPUP, (UINT_PTR) build_conn_menu(), "Conexi\363n");
    AppendMenuA(menu, MF_POPUP, (UINT_PTR) build_control_menu(), "Control");
    AppendMenuA(menu, MF_POPUP, (UINT_PTR) build_record_menu(), "Grabar");

    m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, ID_SHORTCUTS, "Atajos de teclado...");
    AppendMenuA(m, MF_STRING, ID_ABOUT, "Acerca de...");
    AppendMenuA(menu, MF_POPUP, (UINT_PTR) m, "Ayuda");

    return menu;
}

static void show_shortcuts(void) {
    MessageBoxA(g_hwnd,
        "En la ventana del espejo (2.0):\n\n"
        "Clic y arrastrar  Tocar y deslizar en el tel\351fono\n"
        "Rueda del rat\363n  Desplazar\n"
        "Teclado  Escribir en el tel\351fono\n"
        "Flechas  Moverse  \267  Enter  Aceptar  \267  Retroceso  Borrar\n"
        "Esc  Atr\341s\n"
        "Cerrar la ventana  Detener el espejo",
        "Atajos de teclado", MB_OK | MB_ICONINFORMATION);
}

static void show_about(void) {
    MessageBoxA(g_hwnd,
        "Pantalla Espejo 2.0\n"
        "Espejo de pantalla para POCO F6 Pro (1080p, 60 fps, audio espejo).\n"
        "Motor propio, reescrito desde cero (servidor Android + cliente\n"
        "Windows), sin scrcpy ni adb.exe.\n\n"
        "Inspirado en scrcpy v5.0.1, de Romain Vimont y el equipo de\n"
        "Genymobile (licencia Apache 2.0). Gracias a su trabajo existe\n"
        "esta app: sin scrcpy no habr\355a Pantalla Espejo.\n\n"
        "El POCO F6 Pro es de Xiaomi. Esta app no est\341 afiliada a Xiaomi ni a Genymobile.",
        "Acerca de", MB_OK | MB_ICONINFORMATION);
}

/* ---------------- window ---------------- */

static void layout_controls(void) {
    RECT rc;
    int w, h;
    GetClientRect(g_hwnd, &rc);
    w = rc.right - rc.left;
    h = rc.bottom - rc.top;
    if (g_hLog) {
        MoveWindow(g_hLog, 12, 150, w - 24, h - 162, TRUE);
    }
    if (g_hBtnStart) MoveWindow(g_hBtnStart, w - 268, 108, 124, 30, TRUE);
    if (g_hBtnStop) MoveWindow(g_hBtnStop, w - 132, 108, 120, 30, TRUE);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        HWND hTitle, hSub;
        hTitle = CreateWindowExA(0, "STATIC", "Pantalla Espejo",
                                 WS_CHILD | WS_VISIBLE,
                                 12, 12, 500, 30, hwnd, NULL, GetModuleHandle(NULL), NULL);
        SendMessageA(hTitle, WM_SETFONT, (WPARAM) g_hFontTitle, TRUE);
        hSub = CreateWindowExA(0, "STATIC",
                               "POCO F6 Pro  \267  Espejo por USB o WiFi  \267  Elige las opciones en la barra de men\372",
                               WS_CHILD | WS_VISIBLE,
                               14, 44, 560, 18, hwnd, NULL, GetModuleHandle(NULL), NULL);
        SendMessageA(hSub, WM_SETFONT, (WPARAM) g_hFont, TRUE);
        g_hStatus = CreateWindowExA(0, "STATIC", "Dispositivo: buscando...",
                                    WS_CHILD | WS_VISIBLE,
                                    14, 68, 560, 18, hwnd, NULL, GetModuleHandle(NULL), NULL);
        SendMessageA(g_hStatus, WM_SETFONT, (WPARAM) g_hFont, TRUE);
        g_hSummary = CreateWindowExA(0, "STATIC", "",
                                      WS_CHILD | WS_VISIBLE,
                                      14, 88, 560, 18, hwnd, NULL, GetModuleHandle(NULL), NULL);
        SendMessageA(g_hSummary, WM_SETFONT, (WPARAM) g_hFont, TRUE);
        g_hBtnStart = CreateWindowExA(0, "BUTTON", "Iniciar espejo",
                                      WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                      0, 0, 124, 30, hwnd, (HMENU) IDC_BTN_START,
                                      GetModuleHandle(NULL), NULL);
        SendMessageA(g_hBtnStart, WM_SETFONT, (WPARAM) g_hFont, TRUE);
        g_hBtnStop = CreateWindowExA(0, "BUTTON", "Detener",
                                     WS_CHILD | WS_VISIBLE,
                                     0, 0, 120, 30, hwnd, (HMENU) IDC_BTN_STOP,
                                     GetModuleHandle(NULL), NULL);
        SendMessageA(g_hBtnStop, WM_SETFONT, (WPARAM) g_hFont, TRUE);
        g_hLog = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
                                 WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY |
                                 ES_AUTOVSCROLL | WS_VSCROLL,
                                 12, 150, 100, 100, hwnd, (HMENU) IDC_LOG,
                                 GetModuleHandle(NULL), NULL);
        SendMessageA(g_hLog, WM_SETFONT, (WPARAM) g_hFont, TRUE);
        update_summary();
        sync_menu();
        log_line("Pantalla Espejo lista.");
        log_line("Conecta el POCO F6 Pro por USB, con la depuraci\363n USB activada, y pulsa Iniciar espejo.");
        debug_log("APP: ventana principal lista");
        {
            HANDLE h = CreateThread(NULL, 0, DevCheckThread, NULL, 0, NULL);
            if (h) CloseHandle(h);
        }
        return 0;
    }
    case WM_SIZE:
        layout_controls();
        return 0;
    case WM_APP_LOG: {
        char *copy = (char *) lp;
        if (copy) {
            log_append(copy);
            free(copy);
        }
        return 0;
    }
    case WM_APP_EXIT:
        on_mirror_exit((DWORD) lp);
        return 0;
    case WM_APP_DEV: {
        char *msg = (char *) lp;
        if (msg) {
            SetWindowTextA(g_hStatus, msg);
            free(msg);
        }
        update_window_title();
        return 0;
    }
    case WM_APP_TRAY:
        if (lp == WM_RBUTTONUP) {
            POINT pt;
            GetCursorPos(&pt);
            SetForegroundWindow(hwnd);
            if (!g_hTrayMenu) g_hTrayMenu = build_tray_menu();
            sync_menu();
            TrackPopupMenu(g_hTrayMenu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
        } else if (lp == WM_LBUTTONDBLCLK) {
            show_config_window();
        }
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == IDC_BTN_START || id == ID_START) {
            /* Primera vez: guardar la configuración y activar el inicio
               automático, así las próximas veces el espejo arranca solo. */
            if (!g_s.configured) {
                g_s.configured = 1;
                g_s.autostart = 1;
                settings_save();
                sync_menu();
                log_line("Configuraci\363n guardada: la pr\363xima vez el espejo iniciar\341 solo al abrir la app (se puede quitar en Archivo).");
            }
            start_mirror();
            return 0;
        }
        if (id == IDC_BTN_STOP || id == ID_STOP) { stop_mirror(); return 0; }
        switch (id) {
        case ID_EXIT: DestroyWindow(hwnd); return 0;
        case ID_SHOW_CONFIG: show_config_window(); return 0;
        case ID_AUTOSTART:
            g_s.autostart = !g_s.autostart;
            settings_save();
            sync_menu();
            log_line(g_s.autostart
                     ? "Inicio autom\341tico activado: el espejo iniciar\341 solo al abrir la app."
                     : "Inicio autom\341tico desactivado: la app abrir\341 la ventana sin iniciar el espejo.");
            return 0;
        case ID_RES_1080: g_s.resolution = 1080; break;
        case ID_RES_720: g_s.resolution = 720; break;
        case ID_RES_1440: g_s.resolution = 1440; break;
        case ID_FPS_60: g_s.fps = 60; break;
        case ID_FPS_30: g_s.fps = 30; break;
        case ID_CODEC_H264: g_s.codec_h265 = 0; break;
        case ID_CODEC_H265: g_s.codec_h265 = 1; break;
        case ID_BITRATE_8: g_s.bitrate = 8; break;
        case ID_BITRATE_12: g_s.bitrate = 12; break;
        case ID_BITRATE_16: g_s.bitrate = 16; break;
        case ID_AUDIO_MIRROR: g_s.audio_mode = 0; break;
        case ID_AUDIO_DUP: g_s.audio_mode = 1; break;
        case ID_AUDIO_NONE: g_s.audio_mode = 2; break;
        case ID_ACODEC_OPUS: g_s.audio_aac = 0; break;
        case ID_ACODEC_AAC: g_s.audio_aac = 1; break;
        case ID_FULLSCREEN: g_s.fullscreen = !g_s.fullscreen; break;
        case ID_ALWAYSONTOP: g_s.always_on_top = !g_s.always_on_top; break;
        case ID_BORDERLESS: g_s.borderless = !g_s.borderless; break;
        case ID_TURNSCREENOFF: g_s.turn_screen_off = !g_s.turn_screen_off; break;
        case ID_STAYAWAKE: g_s.stay_awake = !g_s.stay_awake; break;
        case ID_CONN_USB: g_s.conn_wifi = 0; break;
        case ID_CONN_WIFI: g_s.conn_wifi = 1; break;
        case ID_CONN_WIFI_IP:
            if (ask_wifi_ip(hwnd)) {
                snprintf(g_s.wifi_ip, sizeof(g_s.wifi_ip), "%s", g_dlgResult);
            }
            break;
        case ID_CONN_FIND: {
            HANDLE h = CreateThread(NULL, 0, DevCheckThread, NULL, 0, NULL);
            if (h) CloseHandle(h);
            SetWindowTextA(g_hStatus, "Dispositivo: buscando...");
            return 0;
        }
        case ID_READONLY: g_s.readonly = !g_s.readonly; break;
        case ID_RECORD: g_s.record = !g_s.record; break;
        case ID_SHORTCUTS: show_shortcuts(); return 0;
        case ID_ABOUT: show_about(); return 0;
        default: return 0;
        }
        settings_save();
        update_summary();
        sync_menu();
        if (g_running) {
            log_line("Cambio guardado. Se aplicar\341 al volver a iniciar el espejo.");
        }
        return 0;
    }
    case WM_CLOSE:
        if (g_running) stop_mirror();
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        tray_remove();
        settings_save();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR cmd, int show) {
    WNDCLASSEXA wc;
    HWND hwnd;
    MSG msg;
    HICON hIcon;
    char exe_path[MAX_PATH];
    char *slash;
    (void) hPrev;
    (void) cmd;

    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH) (COLOR_WINDOW + 1);
    wc.lpszClassName = "PantallaEspejo";
    hIcon = LoadIconA(hInst, MAKEINTRESOURCEA(1));
    if (hIcon) {
        wc.hIcon = hIcon;
        wc.hIconSm = hIcon;
    }
    debug_log("APP: inicio");
    if (!RegisterClassExA(&wc)) {
        char buf[256];
        snprintf(buf, sizeof(buf), "No pude registrar la ventana (codigo %lu).",
                 (unsigned long) GetLastError());
        debug_log("APP: %s", buf);
        MessageBoxA(NULL, buf, APP_TITLE, MB_OK | MB_ICONERROR);
        return 1;
    }
    debug_log("APP: clase registrada");

    if (GetModuleFileNameA(NULL, exe_path, sizeof(exe_path)) == 0) {
        MessageBoxA(NULL, "No pude saber donde esta este .exe.", APP_TITLE, MB_OK | MB_ICONERROR);
        return 1;
    }
    snprintf(g_exe_dir, sizeof(g_exe_dir), "%s", exe_path);
    slash = strrchr(g_exe_dir, '\\');
    if (slash) *slash = '\0';
    /* La configuración vive en %APPDATA% (estable). Junto al .exe no sirve:
       con el .exe único la carpeta es temporal y nueva en cada ejecución. */
    {
        char appdata[MAX_PATH];
        char appdir[MAX_PATH];
        char old_ini[MAX_PATH];
        if (SHGetFolderPathA(NULL, CSIDL_APPDATA, NULL, 0, appdata) == S_OK) {
            snprintf(appdir, sizeof(appdir), "%s\\Pantalla Espejo", appdata);
            CreateDirectoryA(appdir, NULL);
            snprintf(g_ini_path, sizeof(g_ini_path), "%s\\%s", appdir, INI_NAME);
            snprintf(old_ini, sizeof(old_ini), "%s\\%s", g_exe_dir, INI_NAME);
            if (GetFileAttributesA(g_ini_path) == INVALID_FILE_ATTRIBUTES &&
                GetFileAttributesA(old_ini) != INVALID_FILE_ATTRIBUTES) {
                CopyFileA(old_ini, g_ini_path, FALSE);
            }
            {
                /* Migración desde la carpeta vieja %APPDATA%\
                   PantallaEspejo-POCOF6Pro\ (versiones anteriores). */
                char old_appdir[MAX_PATH];
                char old_app_ini[MAX_PATH];
                snprintf(old_appdir, sizeof(old_appdir), "%s\\PantallaEspejo-POCOF6Pro", appdata);
                snprintf(old_app_ini, sizeof(old_app_ini), "%s\\PantallaEspejo-POCOF6Pro.ini", old_appdir);
                if (GetFileAttributesA(g_ini_path) == INVALID_FILE_ATTRIBUTES &&
                    GetFileAttributesA(old_app_ini) != INVALID_FILE_ATTRIBUTES) {
                    CopyFileA(old_app_ini, g_ini_path, FALSE);
                }
            }
        } else {
            snprintf(g_ini_path, sizeof(g_ini_path), "%s\\%s", g_exe_dir, INI_NAME);
        }
    }
    snprintf(g_client_path, sizeof(g_client_path), "%s\\Pantalla Espejo.exe", g_exe_dir);

    g_hFontTitle = CreateFontA(22, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               DEFAULT_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    g_hFont = CreateFontA(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                          DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                          DEFAULT_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");

    settings_load();
    g_hMenu = build_menu();

    hwnd = CreateWindowExA(0, "PantallaEspejo", APP_TITLE,
                           WS_OVERLAPPEDWINDOW,
                           CW_USEDEFAULT, CW_USEDEFAULT, 620, 500,
                           NULL, g_hMenu, hInst, NULL);
    if (!hwnd) {
        char buf[256];
        snprintf(buf, sizeof(buf), "No pude crear la ventana (codigo %lu).",
                 (unsigned long) GetLastError());
        debug_log("APP: %s", buf);
        MessageBoxA(NULL, buf, APP_TITLE, MB_OK | MB_ICONERROR);
        return 1;
    }
    debug_log("APP: ventana creada");
    g_hwnd = hwnd;
    if (hIcon) {
        SendMessageA(hwnd, WM_SETICON, ICON_BIG, (LPARAM) hIcon);
        SendMessageA(hwnd, WM_SETICON, ICON_SMALL, (LPARAM) hIcon);
    }
    /* Show the window always: when the SFX stub (or anything else) starts
       this app with STARTF_USESHOWWINDOW/SW_HIDE, that value arrives here
       as nCmdShow, and ShowWindow(hwnd, nCmdShow) would leave the window
       created but hidden, with the process running and no visible window.
       Except when auto-starting: then the mirror starts at once and the
       window stays hidden (only the tray icon remains). */
    (void) show;
    if (g_s.autostart) {
        ShowWindow(hwnd, SW_HIDE);
    } else {
        ShowWindow(hwnd, SW_SHOWNORMAL);
    }
    UpdateWindow(hwnd);
    if (g_s.autostart) {
        log_line("Inicio autom\341tico con la configuraci\363n guardada.");
        start_mirror();
    }

    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return (int) msg.wParam;
}
