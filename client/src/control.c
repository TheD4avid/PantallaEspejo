/* Control (M5): SDL -> tramas CONTROL.
 *
 * Coordenadas: el ratón va en píxeles de la ventana; se mapean al tamaño
 * del vídeo y se normalizan a 0..65535 (el servidor las escala a la
 * resolución real del teléfono).
 */
#define WIN32_LEAN_AND_MEAN
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "control.h"
#include "protocol.h"

struct pe_control {
    adb_conn *conn;
    int channel;
};

int pe_send_frame(adb_conn *c, int channel, uint8_t type,
                  const uint8_t *body, uint32_t len) {
    uint8_t hdr[5];
    hdr[0] = type;
    hdr[1] = (uint8_t)(len >> 24);
    hdr[2] = (uint8_t)(len >> 16);
    hdr[3] = (uint8_t)(len >> 8);
    hdr[4] = (uint8_t)len;
    if (adb_write(c, channel, hdr, 5) < 0) return -1;
    if (len > 0 && adb_write(c, channel, body, len) < 0) return -1;
    return 0;
}

pe_control *pe_control_create(adb_conn *conn, int channel) {
    pe_control *ctl = (pe_control *)calloc(1, sizeof(*ctl));
    if (!ctl) return NULL;
    ctl->conn = conn;
    ctl->channel = channel;
    return ctl;
}

static int send_touch(pe_control *ctl, uint8_t action, uint16_t nx, uint16_t ny) {
    uint8_t body[5];
    body[0] = action;
    body[1] = (uint8_t)(nx >> 8);
    body[2] = (uint8_t)nx;
    body[3] = (uint8_t)(ny >> 8);
    body[4] = (uint8_t)ny;
    return pe_send_frame(ctl->conn, ctl->channel, PE_MSG_CONTROL, body, sizeof(body));
}

static int send_key(pe_control *ctl, uint8_t keycode) {
    uint8_t body[6] = {4, 0, 0, 0, 0, keycode};
    return pe_send_frame(ctl->conn, ctl->channel, PE_MSG_CONTROL, body, sizeof(body));
}

static int send_text(pe_control *ctl, const char *text) {
    size_t n = strlen(text);
    uint8_t *body = (uint8_t *)malloc(5 + n);
    if (!body) return -1;
    body[0] = 5;
    body[1] = body[2] = body[3] = body[4] = 0;
    memcpy(body + 5, text, n);
    int r = pe_send_frame(ctl->conn, ctl->channel, PE_MSG_CONTROL, body, (uint32_t)(5 + n));
    free(body);
    return r;
}

static int send_scroll(pe_control *ctl, int16_t dx, int16_t dy) {
    uint8_t body[9];
    body[0] = 6;
    body[1] = body[2] = body[3] = body[4] = 0;
    body[5] = (uint8_t)((uint16_t)dx >> 8);
    body[6] = (uint8_t)dx;
    body[7] = (uint8_t)((uint16_t)dy >> 8);
    body[8] = (uint8_t)dy;
    return pe_send_frame(ctl->conn, ctl->channel, PE_MSG_CONTROL, body, sizeof(body));
}

/* Códigos Android (android.view.KeyEvent). */
#define KEYCODE_BACK        4
#define KEYCODE_HOME        3
#define KEYCODE_MENU        82
#define KEYCODE_APP_SWITCH  187
#define KEYCODE_ENTER       66
#define KEYCODE_DEL         67
#define KEYCODE_TAB         61
#define KEYCODE_SPACE       62
#define KEYCODE_DPAD_UP     19
#define KEYCODE_DPAD_DOWN   20
#define KEYCODE_DPAD_LEFT   21
#define KEYCODE_DPAD_RIGHT  22
#define KEYCODE_PAGE_UP     92
#define KEYCODE_PAGE_DOWN   93
#define KEYCODE_MOVE_HOME   122
#define KEYCODE_MOVE_END    123
#define KEYCODE_FORWARD_DEL 112
#define KEYCODE_ESCAPE      111

/* SDL_Keycode -> código Android. -1 si es imprimible (va por TEXT_INPUT). */
static int sdl_key_to_android(SDL_Keycode key) {
    switch (key) {
    case SDLK_RETURN: case SDLK_KP_ENTER: return KEYCODE_ENTER;
    case SDLK_ESCAPE: return KEYCODE_BACK;
    case SDLK_BACKSPACE: return KEYCODE_DEL;
    case SDLK_TAB: return KEYCODE_TAB;
    case SDLK_SPACE: return KEYCODE_SPACE;
    case SDLK_UP: return KEYCODE_DPAD_UP;
    case SDLK_DOWN: return KEYCODE_DPAD_DOWN;
    case SDLK_LEFT: return KEYCODE_DPAD_LEFT;
    case SDLK_RIGHT: return KEYCODE_DPAD_RIGHT;
    case SDLK_PAGEUP: return KEYCODE_PAGE_UP;
    case SDLK_PAGEDOWN: return KEYCODE_PAGE_DOWN;
    case SDLK_HOME: return KEYCODE_MOVE_HOME;
    case SDLK_END: return KEYCODE_MOVE_END;
    case SDLK_DELETE: return KEYCODE_FORWARD_DEL;
    case SDLK_F1: return 131;
    case SDLK_F2: return 132;
    case SDLK_F3: return 133;
    case SDLK_F4: return 134;
    case SDLK_F5: return 135;
    case SDLK_F6: return 136;
    case SDLK_F7: return 137;
    case SDLK_F8: return 138;
    case SDLK_F9: return 139;
    case SDLK_F10: return 140;
    case SDLK_F11: return 141;
    case SDLK_F12: return 142;
    default: return -1;
    }
}

/* Ratón (x,y) en píxeles de ventana -> normalizado 0..65535 del vídeo. */
static void window_to_video(float mx, float my, int win_w, int win_h,
                            int video_w, int video_h,
                            uint16_t *nx, uint16_t *ny) {
    if (win_w <= 0 || win_h <= 0 || video_w <= 0 || video_h <= 0) {
        *nx = *ny = 0;
        return;
    }
    float vx = mx * video_w / win_w;
    float vy = my * video_h / win_h;
    if (vx < 0) vx = 0;
    if (vy < 0) vy = 0;
    if (vx > video_w) vx = video_w;
    if (vy > video_h) vy = video_h;
    *nx = (uint16_t)(vx * 65535 / video_w);
    *ny = (uint16_t)(vy * 65535 / video_h);
}

int pe_control_handle_sdl_event(pe_control *ctl, const SDL_Event *ev,
                                int video_w, int video_h, SDL_WindowID window_id) {
    if (!ctl) return 0;
    switch (ev->type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (ev->button.windowID != window_id) return 0;
        if (ev->button.button != SDL_BUTTON_LEFT) return 0;
        {
            int ww, wh;
            SDL_Window *win = SDL_GetWindowFromID(window_id);
            if (!win || !SDL_GetWindowSize(win, &ww, &wh)) return 0;
            uint16_t nx, ny;
            window_to_video(ev->button.x, ev->button.y, ww, wh, video_w, video_h, &nx, &ny);
            return send_touch(ctl, 1, nx, ny) == 0;
        }
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (ev->button.windowID != window_id) return 0;
        if (ev->button.button != SDL_BUTTON_LEFT) return 0;
        {
            int ww, wh;
            SDL_Window *win = SDL_GetWindowFromID(window_id);
            if (!win || !SDL_GetWindowSize(win, &ww, &wh)) return 0;
            uint16_t nx, ny;
            window_to_video(ev->button.x, ev->button.y, ww, wh, video_w, video_h, &nx, &ny);
            return send_touch(ctl, 2, nx, ny) == 0;
        }
    case SDL_EVENT_MOUSE_MOTION:
        if (ev->motion.windowID != window_id) return 0;
        if (!(ev->motion.state & SDL_BUTTON_LMASK)) return 0;
        {
            int ww, wh;
            SDL_Window *win = SDL_GetWindowFromID(window_id);
            if (!win || !SDL_GetWindowSize(win, &ww, &wh)) return 0;
            uint16_t nx, ny;
            window_to_video(ev->motion.x, ev->motion.y, ww, wh, video_w, video_h, &nx, &ny);
            return send_touch(ctl, 3, nx, ny) == 0;
        }
    case SDL_EVENT_MOUSE_WHEEL:
        if (ev->wheel.windowID != window_id) return 0;
        /* La rueda hacia arriba (y>0) desplaza el contenido hacia abajo. */
        return send_scroll(ctl, (int16_t)(ev->wheel.x * 3),
                           (int16_t)(-ev->wheel.y * 3)) == 0;
    case SDL_EVENT_KEY_DOWN:
        if (ev->key.windowID != window_id) return 0;
        if (ev->key.repeat) return 0;
        {
            int code = sdl_key_to_android(ev->key.key);
            if (code < 0) return 0; /* imprimible: llega por TEXT_INPUT */
            return send_key(ctl, (uint8_t)code) == 0;
        }
    case SDL_EVENT_TEXT_INPUT:
        if (ev->text.windowID != window_id) return 0;
        return send_text(ctl, ev->text.text) == 0;
    default:
        return 0;
    }
}

void pe_control_destroy(pe_control *ctl) {
    free(ctl);
}
