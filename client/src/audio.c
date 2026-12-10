/* Reproducción de audio (M4): Opus -> PCM -> SDL3.
 *
 * El decodificador Opus de FFmpeg escupe PCM s16 a 48 kHz estéreo, que se
 * mete en el SDL_AudioStream. SDL se encarga de la conversión si el
 * dispositivo no acepta ese formato.
 */
#define WIN32_LEAN_AND_MEAN
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/samplefmt.h>

#include "audio.h"

struct pe_audio {
    AVCodecContext *dec;
    SDL_AudioStream *stream;
};

pe_audio *pe_audio_create(void) {
    pe_audio *a = (pe_audio *)calloc(1, sizeof(*a));
    if (!a) return NULL;

    const AVCodec *dec = avcodec_find_decoder(AV_CODEC_ID_OPUS);
    if (!dec) {
        fprintf(stderr, "FFmpeg: no hay decodificador Opus\n");
        free(a);
        return NULL;
    }
    a->dec = avcodec_alloc_context3(dec);
    if (!a->dec) {
        free(a);
        return NULL;
    }
    a->dec->sample_rate = 48000;
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    a->dec->ch_layout = stereo;
    a->dec->request_sample_fmt = AV_SAMPLE_FMT_S16;
    if (avcodec_open2(a->dec, dec, NULL) < 0) {
        fprintf(stderr, "FFmpeg: no se pudo abrir el decodificador Opus\n");
        avcodec_free_context(&a->dec);
        free(a);
        return NULL;
    }

    SDL_AudioSpec spec;
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;
    spec.freq = 48000;
    a->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    if (!a->stream) {
        fprintf(stderr, "SDL_OpenAudioDeviceStream: %s\n", SDL_GetError());
        avcodec_free_context(&a->dec);
        free(a);
        return NULL;
    }
    SDL_ResumeAudioStreamDevice(a->stream);
    return a;
}

int pe_audio_feed(pe_audio *a, const uint8_t *data, size_t len, uint64_t pts_us) {
    (void)pts_us;
    AVPacket *pkt = av_packet_alloc();
    if (!pkt) return -1;
    if (av_new_packet(pkt, (int)len) < 0) {
        av_packet_free(&pkt);
        return -1;
    }
    memcpy(pkt->data, data, len);
    int ret = avcodec_send_packet(a->dec, pkt);
    av_packet_free(&pkt);
    if (ret < 0) {
        if (ret != AVERROR(EAGAIN)) {
            fprintf(stderr, "FFmpeg Opus send_packet: %d\n", ret);
        }
        return -1;
    }

    AVFrame *frame = av_frame_alloc();
    if (!frame) return -1;
    while (1) {
        ret = avcodec_receive_frame(a->dec, frame);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) break;
        if (ret < 0) {
            fprintf(stderr, "FFmpeg Opus receive_frame: %d\n", ret);
            break;
        }
        if (frame->format != AV_SAMPLE_FMT_S16) {
            fprintf(stderr, "FFmpeg Opus: formato %d no soportado (se esperaba s16)\n",
                    frame->format);
            continue;
        }
        int bytes = frame->nb_samples * 2 * 2; /* muestras * canales * 2 bytes */
        SDL_PutAudioStreamData(a->stream, frame->data[0], bytes);
    }
    av_frame_free(&frame);
    return 0;
}

void pe_audio_destroy(pe_audio *a) {
    if (!a) return;
    if (a->stream) SDL_DestroyAudioStream(a->stream);
    if (a->dec) avcodec_free_context(&a->dec);
    free(a);
}
