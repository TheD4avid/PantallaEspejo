/* Grabación MP4 (M6) con libavformat.
 *
 * Annex B -> AVCC: se escanean los códigos de inicio (00 00 01) y cada
 * NAL se reescribe con su longitud de 4 bytes big-endian. El extradata
 * (avcC/hvcC) se construye del primer keyframe; hasta entonces los
 * paquetes se guardan en un búfer.
 */
#define WIN32_LEAN_AND_MEAN
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <windows.h>

#include <libavformat/avformat.h>
#include <libavutil/opt.h>

#include "record.h"
#include "protocol.h"

struct pe_record {
    AVFormatContext *fmt;
    AVStream *video_st;
    AVStream *audio_st;
    int video_codec;
    int fps;
    int header_written;
    char path[MAX_PATH];
    /* Paquetes en espera del primer keyframe (extradata). */
    uint8_t *pending;
    size_t pending_len, pending_cap;
    uint64_t pending_pts;
    int pending_keyframe;
};

/* ---- Lector de bits (para el VPS/SPS de H.265) ---- */
typedef struct {
    const uint8_t *data;
    size_t len;
    size_t bitpos;
} bit_reader;

static uint32_t br_bits(bit_reader *br, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; i++) {
        size_t byte = br->bitpos / 8;
        int bit = 7 - (int)(br->bitpos % 8);
        if (byte >= br->len) return v;
        v = (v << 1) | ((br->data[byte] >> bit) & 1);
        br->bitpos++;
    }
    return v;
}

static uint32_t br_ue(bit_reader *br) {
    int zeros = 0;
    while (br_bits(br, 1) == 0 && zeros < 32) zeros++;
    if (zeros == 0) return 0;
    return ((1u << zeros) - 1) + br_bits(br, zeros);
}

/* Quita los bytes de prevención de emulación (00 00 03 -> 00 00). */
static size_t rbsp(const uint8_t *in, size_t in_len, uint8_t *out) {
    size_t o = 0;
    for (size_t i = 0; i < in_len; i++) {
        if (i + 2 < in_len && in[i] == 0 && in[i + 1] == 0 && in[i + 2] == 3) {
            out[o++] = 0;
            out[o++] = 0;
            i += 2;
        } else {
            out[o++] = in[i];
        }
    }
    return o;
}

/* ---- Annex B: divide un paquete en NALs ---- */
typedef struct {
    const uint8_t *data;
    size_t len;
    int type; /* H.264: tipo bajo (5 bits). H.265: tipo (6 bits). */
} nal_unit;

/* Busca el siguiente código de inicio; devuelve su offset o -1. */
static long find_start_code(const uint8_t *d, size_t len, size_t from) {
    for (size_t i = from; i + 2 < len; i++) {
        if (d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1) return (long)i;
        if (i + 3 < len && d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 0 && d[i + 3] == 1)
            return (long)i;
    }
    return -1;
}

static int split_nals(const uint8_t *data, size_t len, int h265,
                      nal_unit *nals, int max_nals) {
    int count = 0;
    long pos = find_start_code(data, len, 0);
    while (pos >= 0 && count < max_nals) {
        long sc_len = (data[pos + 2] == 1) ? 3 : 4;
        long start = pos + sc_len;
        long next = find_start_code(data, len, (size_t)start);
        long end = (next >= 0) ? next : (long)len;
        if (end > start) {
            nals[count].data = data + start;
            nals[count].len = (size_t)(end - start);
            nals[count].type = h265
                ? (data[start] >> 1) & 0x3F
                : data[start] & 0x1F;
            count++;
        }
        pos = next;
    }
    return count;
}

/* Convierte Annex B a AVCC (longitudes de 4 bytes). */
static uint8_t *annexb_to_avcc(const uint8_t *data, size_t len, int h265,
                               size_t *out_len) {
    nal_unit nals[32];
    int n = split_nals(data, len, h265, nals, 32);
    size_t total = 0;
    for (int i = 0; i < n; i++) total += 4 + nals[i].len;
    uint8_t *out = (uint8_t *)malloc(total > 0 ? total : 1);
    if (!out) return NULL;
    size_t o = 0;
    for (int i = 0; i < n; i++) {
        out[o++] = (uint8_t)(nals[i].len >> 24);
        out[o++] = (uint8_t)(nals[i].len >> 16);
        out[o++] = (uint8_t)(nals[i].len >> 8);
        out[o++] = (uint8_t)nals[i].len;
        memcpy(out + o, nals[i].data, nals[i].len);
        o += nals[i].len;
    }
    *out_len = total;
    return out;
}

/* ---- Extradata H.264 (avcC) ---- */
static uint8_t *build_avcc(const uint8_t *sps, size_t sps_len,
                           const uint8_t *pps, size_t pps_len, int *out_len) {
    if (sps_len < 4 || pps_len < 1) return NULL;
    uint8_t *e = (uint8_t *)malloc(11 + sps_len + pps_len);
    if (!e) return NULL;
    int o = 0;
    e[o++] = 1;            /* configurationVersion */
    e[o++] = sps[1];       /* AVCProfileIndication */
    e[o++] = sps[2];       /* profile_compatibility */
    e[o++] = sps[3];       /* AVCLevelIndication */
    e[o++] = 0xFF;         /* lengthSizeMinusOne = 3 */
    e[o++] = 0xE1;         /* numOfSequenceParameterSets = 1 */
    e[o++] = (uint8_t)(sps_len >> 8);
    e[o++] = (uint8_t)sps_len;
    memcpy(e + o, sps, sps_len);
    o += (int)sps_len;
    e[o++] = 1;            /* numOfPictureParameterSets */
    e[o++] = (uint8_t)(pps_len >> 8);
    e[o++] = (uint8_t)pps_len;
    memcpy(e + o, pps, pps_len);
    o += (int)pps_len;
    *out_len = o;
    return e;
}

/* ---- Extradata H.265 (hvcC) ---- */
typedef struct {
    uint8_t profile_space, tier_flag, profile_idc;
    uint32_t profile_compat;
    uint8_t constraint[6];
    uint8_t level_idc;
    uint8_t chroma_format_idc;
    uint8_t bit_depth_luma_minus8;
    uint8_t bit_depth_chroma_minus8;
} h265_ptl;

static void parse_ptl(bit_reader *br, int max_sub_layers, h265_ptl *ptl) {
    ptl->profile_space = (uint8_t)br_bits(br, 2);
    ptl->tier_flag = (uint8_t)br_bits(br, 1);
    ptl->profile_idc = (uint8_t)br_bits(br, 5);
    ptl->profile_compat = br_bits(br, 32);
    for (int i = 0; i < 6; i++) ptl->constraint[i] = (uint8_t)br_bits(br, 8);
    ptl->level_idc = (uint8_t)br_bits(br, 8);
    /* Las banderas de sub-capa van como dos arrays, no entrelazadas. */
    int prof_present[8] = {0}, level_present[8] = {0};
    for (int i = 0; i < max_sub_layers; i++) prof_present[i] = (int)br_bits(br, 1);
    for (int i = 0; i < max_sub_layers; i++) level_present[i] = (int)br_bits(br, 1);
    if (max_sub_layers > 0) br_bits(br, (8 - max_sub_layers) * 2); /* reserved */
    for (int i = 0; i < max_sub_layers; i++) {
        if (prof_present[i]) br_bits(br, 2 + 1 + 5 + 32 + 48 + 8);
        if (level_present[i]) br_bits(br, 8);
    }
}

static uint8_t *build_hvcc(const uint8_t *vps, size_t vps_len,
                           const uint8_t *sps, size_t sps_len,
                           const uint8_t *pps, size_t pps_len, int *out_len) {
    if (!vps || !sps || !pps) return NULL;
    /* VPS: saltar el NAL header (2 bytes) y leer el profile_tier_level. */
    uint8_t *vps_rbsp = (uint8_t *)malloc(vps_len);
    uint8_t *sps_rbsp = (uint8_t *)malloc(sps_len);
    if (!vps_rbsp || !sps_rbsp) {
        free(vps_rbsp);
        free(sps_rbsp);
        return NULL;
    }
    size_t vps_rbsp_len = rbsp(vps + 2, vps_len - 2, vps_rbsp);
    size_t sps_rbsp_len = rbsp(sps + 2, sps_len - 2, sps_rbsp);
    h265_ptl ptl;
    memset(&ptl, 0, sizeof(ptl));
    bit_reader vbr = {vps_rbsp, vps_rbsp_len, 0};
    br_bits(&vbr, 4 + 3 + 1 + 16); /* id, max_sub_layers, nesting, reserved */
    int max_sub = 0;
    /* Releer max_sub_layers_minus1: está en los bits 4..6 del VPS. */
    max_sub = (vps_rbsp[0] >> 3) & 0x7;
    parse_ptl(&vbr, max_sub, &ptl);
    /* SPS: id, max_sub_layers, nesting, ptl, sps_id, chroma, bit depths. */
    bit_reader sbr = {sps_rbsp, sps_rbsp_len, 0};
    br_bits(&sbr, 4 + 3 + 1);
    parse_ptl(&sbr, max_sub, &ptl);
    br_ue(&sbr); /* sps_seq_parameter_set_id */
    ptl.chroma_format_idc = (uint8_t)br_ue(&sbr);
    if (ptl.chroma_format_idc == 3) br_bits(&sbr, 1);
    br_ue(&sbr); /* pic_width_in_luma_samples */
    br_ue(&sbr); /* pic_height_in_luma_samples */
    if (br_bits(&sbr, 1)) { /* conformance_window_flag */
        br_ue(&sbr);
        br_ue(&sbr);
        br_ue(&sbr);
        br_ue(&sbr);
    }
    ptl.bit_depth_luma_minus8 = (uint8_t)br_ue(&sbr);
    ptl.bit_depth_chroma_minus8 = (uint8_t)br_ue(&sbr);
    free(vps_rbsp);
    free(sps_rbsp);

    uint8_t *e = (uint8_t *)malloc(23 + 2 + vps_len + 2 + sps_len + 2 + pps_len + 12);
    if (!e) return NULL;
    int o = 0;
    e[o++] = 1; /* configurationVersion */
    e[o++] = (uint8_t)((ptl.profile_space << 6) | (ptl.tier_flag << 5) | ptl.profile_idc);
    e[o++] = (uint8_t)(ptl.profile_compat >> 24);
    e[o++] = (uint8_t)(ptl.profile_compat >> 16);
    e[o++] = (uint8_t)(ptl.profile_compat >> 8);
    e[o++] = (uint8_t)ptl.profile_compat;
    for (int i = 0; i < 6; i++) e[o++] = ptl.constraint[i];
    e[o++] = ptl.level_idc;
    e[o++] = 0xF0; /* min_spatial_segmentation_idc = 0 */
    e[o++] = 0xFC; /* parallelismType = 0 */
    e[o++] = (uint8_t)(0xFC | ptl.chroma_format_idc);
    e[o++] = (uint8_t)(0xF8 | ptl.bit_depth_luma_minus8);
    e[o++] = (uint8_t)(0xF8 | ptl.bit_depth_chroma_minus8);
    e[o++] = 0; e[o++] = 0; /* avgFrameRate */
    e[o++] = (uint8_t)((0 << 6) | (1 << 3) | (1 << 2) | 3); /* const, layers, nested, lengthSizeMinusOne=3 */
    e[o++] = 3; /* numOfArrays */
    const uint8_t *arr[3] = {vps, sps, pps};
    const size_t arr_len[3] = {vps_len, sps_len, pps_len};
    const int arr_type[3] = {32, 33, 34};
    for (int a = 0; a < 3; a++) {
        e[o++] = (uint8_t)(0x80 | arr_type[a]); /* completeness + type */
        e[o++] = 0; e[o++] = 1; /* numNalus = 1 */
        e[o++] = (uint8_t)(arr_len[a] >> 8);
        e[o++] = (uint8_t)arr_len[a];
        memcpy(e + o, arr[a], arr_len[a]);
        o += (int)arr_len[a];
    }
    *out_len = o;
    return e;
}

/* ---- OpusHead (19 bytes) ---- */
static void build_opus_head(uint8_t out[19]) {
    memcpy(out, "OpusHead", 8);
    out[8] = 1;   /* version */
    out[9] = 2;   /* canales */
    out[10] = 0x38; out[11] = 0x01; /* pre_skip = 312 */
    out[12] = 0x80; out[13] = 0xBB; out[14] = 0x00; out[15] = 0x00; /* 48000 */
    out[16] = 0; out[17] = 0; /* output gain */
    out[18] = 0; /* channel mapping family */
}

pe_record *pe_record_create(int video_codec, int fps, int audio) {
    pe_record *r = (pe_record *)calloc(1, sizeof(*r));
    if (!r) return NULL;
    r->video_codec = video_codec;
    r->fps = fps > 0 ? fps : 60;

    /* Ruta: %USERPROFILE%\Videos\Pantalla Espejo-AAAAMMDD-HHMMSS.mp4 */
    char userprofile[MAX_PATH] = {0};
    GetEnvironmentVariableA("USERPROFILE", userprofile, sizeof(userprofile));
    time_t now = time(NULL);
    struct tm tmv;
    localtime_s(&tmv, &now);
    snprintf(r->path, sizeof(r->path), "%s\\Videos\\Pantalla Espejo-%04d%02d%02d-%02d%02d%02d.mp4",
             userprofile, tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
             tmv.tm_hour, tmv.tm_min, tmv.tm_sec);

    if (avformat_alloc_output_context2(&r->fmt, NULL, "mp4", r->path) < 0) {
        fprintf(stderr, "Grabación: no se pudo crear %s\n", r->path);
        free(r);
        return NULL;
    }
    r->video_st = avformat_new_stream(r->fmt, NULL);
    if (!r->video_st) {
        avformat_free_context(r->fmt);
        free(r);
        return NULL;
    }
    r->video_st->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
    r->video_st->codecpar->codec_id =
            video_codec == PE_CODEC_H265 ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264;
    r->video_st->time_base = (AVRational){1, 1000000};
    if (audio) {
        r->audio_st = avformat_new_stream(r->fmt, NULL);
        if (r->audio_st) {
            r->audio_st->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
            r->audio_st->codecpar->codec_id = AV_CODEC_ID_OPUS;
            r->audio_st->codecpar->sample_rate = 48000;
            r->audio_st->codecpar->ch_layout.nb_channels = 2;
            r->audio_st->time_base = (AVRational){1, 48000};
            uint8_t head[19];
            build_opus_head(head);
            r->audio_st->codecpar->extradata = (uint8_t *)av_malloc(19);
            if (r->audio_st->codecpar->extradata) {
                memcpy(r->audio_st->codecpar->extradata, head, 19);
                r->audio_st->codecpar->extradata_size = 19;
            }
        }
    }
    printf("Grabando en: %s\n", r->path);
    return r;
}

/* Construye el extradata del primer keyframe y escribe la cabecera. */
static int ensure_header(pe_record *r, const uint8_t *data, size_t len) {
    int h265 = (r->video_codec == PE_CODEC_H265);
    nal_unit nals[32];
    int n = split_nals(data, len, h265, nals, 32);
    const uint8_t *sps = NULL, *pps = NULL, *vps = NULL;
    size_t sps_len = 0, pps_len = 0, vps_len = 0;
    for (int i = 0; i < n; i++) {
        if (!h265 && nals[i].type == 7) { sps = nals[i].data; sps_len = nals[i].len; }
        if (!h265 && nals[i].type == 8) { pps = nals[i].data; pps_len = nals[i].len; }
        if (h265 && nals[i].type == 32) { vps = nals[i].data; vps_len = nals[i].len; }
        if (h265 && nals[i].type == 33) { sps = nals[i].data; sps_len = nals[i].len; }
        if (h265 && nals[i].type == 34) { pps = nals[i].data; pps_len = nals[i].len; }
    }
    uint8_t *extradata = NULL;
    int extradata_len = 0;
    if (!h265) {
        extradata = build_avcc(sps, sps_len, pps, pps_len, &extradata_len);
    } else {
        extradata = build_hvcc(vps, vps_len, sps, sps_len, pps, pps_len, &extradata_len);
    }
    if (!extradata) {
        fprintf(stderr, "Grabación: no se pudo construir el extradata del vídeo\n");
        return -1;
    }
    r->video_st->codecpar->extradata = extradata;
    r->video_st->codecpar->extradata_size = extradata_len;
    if (!(r->fmt->oformat->flags & AVFMT_NOFILE)) {
        if (avio_open(&r->fmt->pb, r->path, AVIO_FLAG_WRITE) < 0) {
            fprintf(stderr, "Grabación: no se pudo abrir %s\n", r->path);
            return -1;
        }
    }
    if (avformat_write_header(r->fmt, NULL) < 0) {
        fprintf(stderr, "Grabación: no se pudo escribir la cabecera MP4\n");
        return -1;
    }
    r->header_written = 1;
    return 0;
}

static int write_video_packet(pe_record *r, const uint8_t *data, size_t len,
                              uint64_t pts_us, int keyframe) {
    int h265 = (r->video_codec == PE_CODEC_H265);
    size_t avcc_len = 0;
    uint8_t *avcc = annexb_to_avcc(data, len, h265, &avcc_len);
    if (!avcc) return -1;
    AVPacket *pkt = av_packet_alloc();
    if (!pkt) {
        free(avcc);
        return -1;
    }
    if (av_new_packet(pkt, (int)avcc_len) < 0) {
        av_packet_free(&pkt);
        free(avcc);
        return -1;
    }
    memcpy(pkt->data, avcc, avcc_len);
    free(avcc);
    pkt->stream_index = r->video_st->index;
    pkt->pts = (int64_t)pts_us;
    pkt->dts = pkt->pts;
    pkt->duration = 1000000 / r->fps;
    if (keyframe) pkt->flags |= AV_PKT_FLAG_KEY;
    int ret = av_interleaved_write_frame(r->fmt, pkt);
    av_packet_free(&pkt);
    return ret < 0 ? -1 : 0;
}

int pe_record_write_video(pe_record *r, const uint8_t *data, size_t len,
                          uint64_t pts_us, int keyframe) {
    if (!r) return -1;
    if (!r->header_written) {
        if (!keyframe) {
            /* Guardar el paquete hasta el primer keyframe. */
            if (len > r->pending_cap) {
                free(r->pending);
                r->pending = (uint8_t *)malloc(len);
                if (!r->pending) return -1;
                r->pending_cap = len;
            }
            memcpy(r->pending, data, len);
            r->pending_len = len;
            r->pending_pts = pts_us;
            r->pending_keyframe = keyframe;
            return 0;
        }
        if (ensure_header(r, data, len) != 0) return -1;
        if (r->pending_len > 0) {
            /* El paquete guardado era anterior al keyframe: se descarta
             * (no se puede decodificar sin SPS/PPS). */
            r->pending_len = 0;
        }
    }
    return write_video_packet(r, data, len, pts_us, keyframe);
}

int pe_record_write_audio(pe_record *r, const uint8_t *data, size_t len,
                          uint64_t pts_us) {
    if (!r || !r->audio_st || !r->header_written) return -1;
    AVPacket *pkt = av_packet_alloc();
    if (!pkt) return -1;
    if (av_new_packet(pkt, (int)len) < 0) {
        av_packet_free(&pkt);
        return -1;
    }
    memcpy(pkt->data, data, len);
    pkt->stream_index = r->audio_st->index;
    /* Opus: 20 ms por paquete = 960 muestras a 48 kHz. */
    pkt->pts = (int64_t)(pts_us * 48 / 1000);
    pkt->dts = pkt->pts;
    pkt->duration = 960;
    int ret = av_interleaved_write_frame(r->fmt, pkt);
    av_packet_free(&pkt);
    return ret < 0 ? -1 : 0;
}

const char *pe_record_path(pe_record *r) {
    return r ? r->path : NULL;
}

void pe_record_close(pe_record *r) {
    if (!r) return;
    if (r->header_written) av_write_trailer(r->fmt);
    if (r->fmt && !(r->fmt->oformat->flags & AVFMT_NOFILE) && r->fmt->pb) {
        avio_closep(&r->fmt->pb);
    }
    if (r->fmt) avformat_free_context(r->fmt);
    free(r->pending);
    free(r);
}
