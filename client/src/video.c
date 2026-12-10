/* Decodificación de vídeo con FFmpeg + dibujo con SDL3 (M3).
 *
 * El servidor manda paquetes Annex B (SPS/PPS antepuestos a cada keyframe,
 * así el decodificador no necesita estado previo). Se decodifica por
 * software (el códec por hardware D3D11VA queda para una optimización
 * posterior; a 1080p60 el software va sobrado en una PC moderna).
 *
 * El primer frame define el tamaño de la ventana; si llega un INFO con
 * otra resolución (rotación), la ventana se reajusta.
 */
#define WIN32_LEAN_AND_MEAN
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>

#include "video.h"
#include "protocol.h"

struct pe_video {
    AVCodecContext *dec;
    SDL_Window *window;
    SDL_Renderer *renderer;
    SDL_Texture *texture;
    int width, height;
    char title[256];
};

pe_video *pe_video_create(const pe_config *cfg, const char *title) {
    pe_video *v = (pe_video *)calloc(1, sizeof(*v));
    if (!v) return NULL;
    snprintf(v->title, sizeof(v->title), "%s", title ? title : "Pantalla Espejo");
    int codec = cfg ? cfg->codec : PE_CODEC_H264;

    const AVCodec *dec = avcodec_find_decoder(
            codec == PE_CODEC_H265 ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264);
    if (!dec) {
        fprintf(stderr, "FFmpeg: no hay decodificador %s\n",
                codec == PE_CODEC_H265 ? "H.265" : "H.264");
        free(v);
        return NULL;
    }
    v->dec = avcodec_alloc_context3(dec);
    if (!v->dec) {
        free(v);
        return NULL;
    }
    v->dec->thread_count = 4;
    if (avcodec_open2(v->dec, dec, NULL) < 0) {
        fprintf(stderr, "FFmpeg: no se pudo abrir el decodificador\n");
        avcodec_free_context(&v->dec);
        free(v);
        return NULL;
    }

    v->window = SDL_CreateWindow(v->title, 540, 1200,
            SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!v->window) {
        fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        avcodec_free_context(&v->dec);
        free(v);
        return NULL;
    }
    v->renderer = SDL_CreateRenderer(v->window, NULL);
    if (!v->renderer) {
        fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError());
        SDL_DestroyWindow(v->window);
        avcodec_free_context(&v->dec);
        free(v);
        return NULL;
    }
    SDL_SetWindowTitle(v->window, v->title);
    /* Opciones de ventana (M6): pantalla completa, siempre encima, sin
     * bordes. Se aplican al crearla; el primer frame ajusta el tamaño. */
    if (cfg) {
        if (cfg->fullscreen) SDL_SetWindowFullscreen(v->window, true);
        if (cfg->always_on_top) SDL_SetWindowAlwaysOnTop(v->window, true);
        if (cfg->borderless) SDL_SetWindowBordered(v->window, false);
    }
    return v;
}

/* Ajusta la ventana al tamaño del vídeo (sin pasar el 85% de la pantalla). */
static void resize_window(pe_video *v, int w, int h) {
    SDL_DisplayID display = SDL_GetPrimaryDisplay();
    int max_w = 1632, max_h = 918; /* 85% de 1920x1080 por defecto */
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(display);
    if (mode) {
        max_w = (int)(mode->w * 0.85);
        max_h = (int)(mode->h * 0.85);
    }
    int dw = w, dh = h;
    if (dh > max_h) {
        dw = (int)((double)w * max_h / h);
        dh = max_h;
    }
    if (dw > max_w) {
        dh = (int)((double)h * max_w / w);
        dw = max_w;
    }
    SDL_SetWindowSize(v->window, dw, dh);
    SDL_SetWindowPosition(v->window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
}

int pe_video_feed(pe_video *v, const uint8_t *data, size_t len, uint64_t pts_us, int keyframe) {
    (void)pts_us;
    (void)keyframe;
    AVPacket *pkt = av_packet_alloc();
    if (!pkt) return -1;
    if (av_new_packet(pkt, (int)len) < 0) {
        av_packet_free(&pkt);
        return -1;
    }
    memcpy(pkt->data, data, len);
    int ret = avcodec_send_packet(v->dec, pkt);
    av_packet_free(&pkt);
    if (ret < 0) {
        if (ret != AVERROR(EAGAIN)) {
            fprintf(stderr, "FFmpeg send_packet: %d\n", ret);
        }
        return -1;
    }

    AVFrame *frame = av_frame_alloc();
    if (!frame) return -1;
    while (1) {
        ret = avcodec_receive_frame(v->dec, frame);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) break;
        if (ret < 0) {
            fprintf(stderr, "FFmpeg receive_frame: %d\n", ret);
            break;
        }
        if (frame->format != AV_PIX_FMT_YUV420P) {
            /* Por ahora solo se acepta YUV420P (lo que escupe el encoder
             * de Android por defecto). Otros formatos quedan para M3.1. */
            fprintf(stderr, "FFmpeg: formato %d no soportado (se esperaba YUV420P)\n",
                    frame->format);
            continue;
        }
        if (!v->texture || v->width != frame->width || v->height != frame->height) {
            if (v->texture) SDL_DestroyTexture(v->texture);
            v->width = frame->width;
            v->height = frame->height;
            v->texture = SDL_CreateTexture(v->renderer, SDL_PIXELFORMAT_IYUV,
                    SDL_TEXTUREACCESS_STREAMING, v->width, v->height);
            if (!v->texture) {
                fprintf(stderr, "SDL_CreateTexture: %s\n", SDL_GetError());
                continue;
            }
            resize_window(v, v->width, v->height);
        }
        SDL_UpdateYUVTexture(v->texture, NULL,
                frame->data[0], frame->linesize[0],
                frame->data[1], frame->linesize[1],
                frame->data[2], frame->linesize[2]);
        SDL_SetRenderDrawColor(v->renderer, 0, 0, 0, 255);
        SDL_RenderClear(v->renderer);
        SDL_RenderTexture(v->renderer, v->texture, NULL, NULL);
        SDL_RenderPresent(v->renderer);
    }
    av_frame_free(&frame);
    return 0;
}

void pe_video_set_title(pe_video *v, const char *title) {
    if (!v || !title) return;
    snprintf(v->title, sizeof(v->title), "%s", title);
    if (v->window) SDL_SetWindowTitle(v->window, v->title);
}

void pe_video_get_size(pe_video *v, int *w, int *h) {
    if (w) *w = v ? v->width : 0;
    if (h) *h = v ? v->height : 0;
}

unsigned int pe_video_get_window_id(pe_video *v) {
    if (!v || !v->window) return 0;
    return SDL_GetWindowID(v->window);
}

void pe_video_destroy(pe_video *v) {
    if (!v) return;
    if (v->texture) SDL_DestroyTexture(v->texture);
    if (v->renderer) SDL_DestroyRenderer(v->renderer);
    if (v->window) SDL_DestroyWindow(v->window);
    if (v->dec) avcodec_free_context(&v->dec);
    free(v);
}
