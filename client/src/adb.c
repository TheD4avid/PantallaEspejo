/* Cliente ADB (host) en proceso — M2 (USB) y M6 (WiFi por TCP).
 * Protocolo ADB sobre USB con libusb, o sobre TCP (puerto 5555).
 * Sin adb.exe.
 */
#define WIN32_LEAN_AND_MEAN
#include "adb.h"
#include "rsa.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <libusb-1.0/libusb.h>

/* Comandos ADB (little-endian en el cable). */
#define CMD_CNXN 0x4e584e43u
#define CMD_AUTH 0x48545541u
#define CMD_OPEN 0x4e45504fu
#define CMD_OKAY 0x59414b4fu
#define CMD_CLSE 0x45534c43u
#define CMD_WRTE 0x45545257u

#define MAX_CHANNELS 8
#define USB_TIMEOUT_MS 5000

static libusb_context *g_usb;
static int g_usb_refs;

typedef struct {
    uint32_t command, arg0, arg1, data_length, data_checksum, magic;
} adb_msg;

struct adb_conn {
    libusb_device_handle *handle;
    uint8_t ep_in, ep_out;
    SOCKET sock;       /* INVALID_SOCKET si es USB */
    int use_tcp;       /* 1 = transporte TCP (WiFi) */
    uint32_t next_local_id;
    uint32_t max_payload;
    char key_path[512];
    struct {
        int in_use;
        uint32_t local_id, remote_id;
        uint8_t pending[ADB_MAX_PAYLOAD];
        int pending_len;
    } ch[MAX_CHANNELS];
};

static int usb_init(void) {
    if (g_usb) { g_usb_refs++; return 0; }
    if (libusb_init(&g_usb) != 0) return -1;
    g_usb_refs = 1;
    return 0;
}

/* ---- Transporte USB ---- */
static int usb_write(adb_conn *c, const uint8_t *data, int len, int timeout_ms) {
    int done = 0;
    while (done < len) {
        int n = 0;
        int r = libusb_bulk_transfer(c->handle, c->ep_out,
                                     (unsigned char *)data + done, len - done, &n, timeout_ms);
        if (r != 0) return -1;
        done += n;
    }
    return done;
}

static int usb_read(adb_conn *c, uint8_t *buf, int len, int timeout_ms) {
    int done = 0;
    while (done < len) {
        int n = 0;
        int r = libusb_bulk_transfer(c->handle, c->ep_in,
                                     buf + done, len - done, &n, timeout_ms);
        if (r != 0) return -1;
        if (n == 0) return -1;
        done += n;
    }
    return done;
}

/* ---- Transporte TCP (WiFi, M6) ---- */
static int tcp_write(adb_conn *c, const uint8_t *data, int len, int timeout_ms) {
    int done = 0;
    while (done < len) {
        fd_set wf;
        FD_ZERO(&wf);
        FD_SET(c->sock, &wf);
        struct timeval tv = {timeout_ms / 1000, (timeout_ms % 1000) * 1000};
        if (select(0, NULL, &wf, NULL, &tv) <= 0) return -1;
        int n = send(c->sock, (const char *)data + done, len - done, 0);
        if (n <= 0) return -1;
        done += n;
    }
    return done;
}

static int tcp_read(adb_conn *c, uint8_t *buf, int len, int timeout_ms) {
    int done = 0;
    while (done < len) {
        fd_set rf;
        FD_ZERO(&rf);
        FD_SET(c->sock, &rf);
        struct timeval tv = {timeout_ms / 1000, (timeout_ms % 1000) * 1000};
        if (select(0, &rf, NULL, NULL, &tv) <= 0) return -1;
        int n = recv(c->sock, (char *)buf + done, len - done, 0);
        if (n <= 0) return -1;
        done += n;
    }
    return done;
}

static int transport_write(adb_conn *c, const uint8_t *data, int len, int timeout_ms) {
    return c->use_tcp ? tcp_write(c, data, len, timeout_ms)
                      : usb_write(c, data, len, timeout_ms);
}

static int transport_read(adb_conn *c, uint8_t *buf, int len, int timeout_ms) {
    return c->use_tcp ? tcp_read(c, buf, len, timeout_ms)
                      : usb_read(c, buf, len, timeout_ms);
}

/* ---- Framing ADB ---- */
static uint32_t adb_checksum(const uint8_t *data, size_t len) {
    uint32_t sum = 0;
    for (size_t i = 0; i < len; i++) sum += data[i];
    return sum;
}

static void put32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int send_msg(adb_conn *c, uint32_t cmd, uint32_t arg0, uint32_t arg1,
                    const uint8_t *data, uint32_t len) {
    uint8_t hdr[24];
    put32le(hdr + 0, cmd);
    put32le(hdr + 4, arg0);
    put32le(hdr + 8, arg1);
    put32le(hdr + 12, len);
    put32le(hdr + 16, adb_checksum(data, len));
    put32le(hdr + 20, cmd ^ 0xFFFFFFFFu);
    if (transport_write(c, hdr, 24, USB_TIMEOUT_MS) < 0) return -1;
    if (len > 0 && transport_write(c, data, (int)len, USB_TIMEOUT_MS) < 0) return -1;
    return 0;
}

static int recv_msg(adb_conn *c, adb_msg *m, uint8_t *payload, int timeout_ms) {
    uint8_t hdr[24];
    if (transport_read(c, hdr, 24, timeout_ms) < 0) return -1;
    m->command = get32le(hdr + 0);
    m->arg0 = get32le(hdr + 4);
    m->arg1 = get32le(hdr + 8);
    m->data_length = get32le(hdr + 12);
    m->data_checksum = get32le(hdr + 16);
    m->magic = get32le(hdr + 20);
    if (m->magic != (m->command ^ 0xFFFFFFFFu)) return -1;
    if (m->data_length > ADB_MAX_PAYLOAD) return -1;
    if (m->data_length > 0) {
        if (transport_read(c, payload, (int)m->data_length, timeout_ms) < 0) return -1;
        if (adb_checksum(payload, m->data_length) != m->data_checksum) return -1;
    }
    return 0;
}

/* ---- Enumeración ---- */
static int is_adb_interface(const struct libusb_interface_descriptor *d) {
    return d->bInterfaceClass == 255 && d->bInterfaceSubClass == 66
        && d->bInterfaceProtocol == 1;
}

int adb_list_devices(adb_device **out) {
    if (usb_init() != 0) return -1;
    libusb_device **list = NULL;
    ssize_t n = libusb_get_device_list(g_usb, &list);
    if (n < 0) return -1;
    adb_device *res = NULL;
    int count = 0;
    for (ssize_t i = 0; i < n; i++) {
        struct libusb_device_descriptor dd;
        if (libusb_get_device_descriptor(list[i], &dd) != 0) continue;
        struct libusb_config_descriptor *cfg = NULL;
        if (libusb_get_active_config_descriptor(list[i], &cfg) != 0) {
            if (libusb_get_config_descriptor(list[i], 0, &cfg) != 0) continue;
        }
        int found = 0;
        for (int j = 0; j < (int)cfg->bNumInterfaces && !found; j++)
            for (int k = 0; k < cfg->interface[j].num_altsetting; k++)
                if (is_adb_interface(&cfg->interface[j].altsetting[k])) found = 1;
        libusb_free_config_descriptor(cfg);
        if (!found) continue;
        res = (adb_device *)realloc(res, sizeof(adb_device) * (size_t)(count + 1));
        memset(&res[count], 0, sizeof(adb_device));
        res[count].usb_dev = list[i];
        libusb_ref_device(list[i]);
        res[count].vid = dd.idVendor;
        res[count].pid = dd.idProduct;
        res[count].bus = libusb_get_bus_number(list[i]);
        res[count].addr = libusb_get_device_address(list[i]);
        libusb_device_handle *h = NULL;
        if (libusb_open(list[i], &h) == 0) {
            if (dd.iSerialNumber) {
                unsigned char s[128];
                int r = libusb_get_string_descriptor_ascii(h, dd.iSerialNumber, s, sizeof(s));
                if (r > 0) snprintf(res[count].serial, sizeof(res[count].serial), "%s", s);
            }
            libusb_close(h);
        }
        count++;
    }
    libusb_free_device_list(list, 1);
    *out = res;
    return count;
}

void adb_free_devices(adb_device *list, int n) {
    if (!list) return;
    for (int i = 0; i < n; i++) libusb_unref_device((libusb_device *)list[i].usb_dev);
    free(list);
}

/* ---- Conexión ---- */
static int find_adb_endpoints(libusb_device *dev, uint8_t *ep_in, uint8_t *ep_out,
                              int *ifnum) {
    struct libusb_config_descriptor *cfg = NULL;
    if (libusb_get_active_config_descriptor(dev, &cfg) != 0) {
        if (libusb_get_config_descriptor(dev, 0, &cfg) != 0) return -1;
    }
    int ok = -1;
    for (int j = 0; j < (int)cfg->bNumInterfaces && ok != 0; j++) {
        for (int k = 0; k < cfg->interface[j].num_altsetting; k++) {
            const struct libusb_interface_descriptor *d = &cfg->interface[j].altsetting[k];
            if (!is_adb_interface(d)) continue;
            for (int e = 0; e < (int)d->bNumEndpoints; e++) {
                const struct libusb_endpoint_descriptor *ed = &d->endpoint[e];
                if ((ed->bmAttributes & 0x03) != LIBUSB_TRANSFER_TYPE_BULK) continue;
                if (ed->bEndpointAddress & 0x80) *ep_in = ed->bEndpointAddress;
                else *ep_out = ed->bEndpointAddress;
            }
            *ifnum = d->bInterfaceNumber;
            ok = 0;
        }
    }
    libusb_free_config_descriptor(cfg);
    return ok;
}

static const char *default_key_path(char *buf, size_t cap) {
    const char *home = getenv("USERPROFILE");
    if (!home) home = getenv("HOME");
    if (!home) return NULL;
    snprintf(buf, cap, "%s\\.android\\adbkey", home);
    return buf;
}

/* Handshake CNXN (+AUTH si el teléfono lo pide). Compartido por USB y
 * TCP. Devuelve 0 conectado, 1 el teléfono pidió autorización, -1 error. */
static int do_handshake(adb_conn *c) {
    static const char host_id[] = "host::";
    if (send_msg(c, CMD_CNXN, ADB_VERSION, ADB_MAX_PAYLOAD,
                 (const uint8_t *)host_id, (uint32_t)sizeof(host_id)) != 0) {
        return -1;
    }
    uint8_t payload[ADB_MAX_PAYLOAD];
    adb_msg m;
    if (recv_msg(c, &m, payload, USB_TIMEOUT_MS) != 0) return -1;
    /* El teléfono puede pedir AUTH (token de 20 bytes). */
    if (m.command == CMD_AUTH && m.arg0 == 1 && m.data_length == 20) {
        uint8_t sig[512];
        size_t sig_len = 0;
        if (pe_rsa_sign_file(c->key_path, payload, sig, &sig_len) != 0) return -1;
        if (send_msg(c, CMD_AUTH, 2, 0, sig, (uint32_t)sig_len) != 0) return -1;
        if (recv_msg(c, &m, payload, USB_TIMEOUT_MS) != 0) return -1;
        if (m.command == CMD_AUTH) {
            /* El teléfono aún no confía en la clave: hay que aceptar el
             * diálogo en el teléfono y reintentar. */
            return 1;
        }
    }
    if (m.command != CMD_CNXN) return -1;
    c->max_payload = m.arg1 ? m.arg1 : ADB_MAX_PAYLOAD;
    return 0;
}

int adb_connect(adb_device *dev, const char *key_path, adb_conn **out) {
    if (usb_init() != 0) return -1;
    adb_conn *c = (adb_conn *)calloc(1, sizeof(*c));
    if (!c) return -1;
    c->sock = INVALID_SOCKET;
    if (key_path) snprintf(c->key_path, sizeof(c->key_path), "%s", key_path);
    else if (!default_key_path(c->key_path, sizeof(c->key_path))) { free(c); return -1; }
    c->next_local_id = 1;

    libusb_device *usbdev = (libusb_device *)dev->usb_dev;
    if (libusb_open(usbdev, &c->handle) != 0) { free(c); return -1; }
    uint8_t ep_in = 0, ep_out = 0;
    int ifnum = -1;
    if (find_adb_endpoints(usbdev, &ep_in, &ep_out, &ifnum) != 0 || !ep_in || !ep_out) {
        libusb_close(c->handle); free(c); return -1;
    }
    c->ep_in = ep_in;
    c->ep_out = ep_out;
    if (libusb_claim_interface(c->handle, ifnum) != 0) {
        libusb_close(c->handle); free(c); return -1;
    }

    int r = do_handshake(c);
    if (r != 0) {
        libusb_close(c->handle);
        free(c);
        return r;
    }
    *out = c;
    return 0;
}

/* Conecta por TCP (WiFi) al puerto 5555 del teléfono. */
int adb_connect_tcp(const char *ip, int port, const char *key_path, adb_conn **out) {
    static int wsa_done;
    if (!wsa_done) {
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return -1;
        wsa_done = 1;
    }
    adb_conn *c = (adb_conn *)calloc(1, sizeof(*c));
    if (!c) return -1;
    c->sock = INVALID_SOCKET;
    c->use_tcp = 1;
    if (key_path) snprintf(c->key_path, sizeof(c->key_path), "%s", key_path);
    else if (!default_key_path(c->key_path, sizeof(c->key_path))) { free(c); return -1; }
    c->next_local_id = 1;

    c->sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (c->sock == INVALID_SOCKET) { free(c); return -1; }
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1) {
        closesocket(c->sock);
        free(c);
        return -1;
    }
    /* Timeout de conexión de 3 s. */
    unsigned long nonblock = 1;
    ioctlsocket(c->sock, FIONBIO, &nonblock);
    if (connect(c->sock, (struct sockaddr *)&addr, sizeof(addr)) != 0
        && WSAGetLastError() != WSAEWOULDBLOCK) {
        closesocket(c->sock);
        free(c);
        return -1;
    }
    fd_set wf;
    FD_ZERO(&wf);
    FD_SET(c->sock, &wf);
    struct timeval tv = {3, 0};
    if (select(0, NULL, &wf, NULL, &tv) <= 0) {
        closesocket(c->sock);
        free(c);
        return -1;
    }
    nonblock = 0;
    ioctlsocket(c->sock, FIONBIO, &nonblock);

    int r = do_handshake(c);
    if (r != 0) {
        closesocket(c->sock);
        free(c);
        return r;
    }
    *out = c;
    return 0;
}

/* Pide al teléfono (por USB) que reinicie adbd en modo TCP en el puerto.
 * Devuelve 0 si el teléfono aceptó. */
int adb_tcpip(adb_conn *c, int port) {
    char service[32];
    snprintf(service, sizeof(service), "tcpip:%d", port);
    int ch = adb_open(c, service);
    if (ch < 0) return -1;
    uint8_t resp[512];
    int r = adb_read(c, ch, resp, sizeof(resp), USB_TIMEOUT_MS);
    adb_close_channel(c, ch);
    return r > 0 ? 0 : -1;
}

/* ---- Canales ---- */
static int alloc_channel(adb_conn *c, uint32_t *local_id) {
    for (int i = 0; i < MAX_CHANNELS; i++) {
        if (!c->ch[i].in_use) {
            c->ch[i].in_use = 1;
            c->ch[i].local_id = c->next_local_id;
            c->next_local_id += 2; /* ids impares para el host */
            c->ch[i].remote_id = 0;
            c->ch[i].pending_len = 0;
            *local_id = c->ch[i].local_id;
            return i;
        }
    }
    return -1;
}

static int find_channel(adb_conn *c, uint32_t local_id) {
    for (int i = 0; i < MAX_CHANNELS; i++)
        if (c->ch[i].in_use && c->ch[i].local_id == local_id) return i;
    return -1;
}

int adb_open(adb_conn *c, const char *service) {
    uint32_t local_id;
    int idx = alloc_channel(c, &local_id);
    if (idx < 0) return -1;
    if (send_msg(c, CMD_OPEN, local_id, 0,
                 (const uint8_t *)service, (uint32_t)strlen(service) + 1) != 0) {
        c->ch[idx].in_use = 0;
        return -1;
    }
    uint8_t payload[ADB_MAX_PAYLOAD];
    adb_msg m;
    for (;;) {
        if (recv_msg(c, &m, payload, USB_TIMEOUT_MS) != 0) {
            c->ch[idx].in_use = 0;
            return -1;
        }
        if (m.command == CMD_OKAY && m.arg0 == local_id) {
            c->ch[idx].remote_id = m.arg1;
            return idx;
        }
        if (m.command == CMD_CLSE && m.arg0 == local_id) {
            c->ch[idx].in_use = 0;
            return -1;
        }
        /* Otro mensaje (p. ej. WRTE de otro canal): se ignora aquí. */
    }
}

int adb_write(adb_conn *c, int channel, const uint8_t *data, size_t len) {
    if (channel < 0 || channel >= MAX_CHANNELS || !c->ch[channel].in_use) return -1;
    uint32_t local = c->ch[channel].local_id;
    uint32_t remote = c->ch[channel].remote_id;
    size_t off = 0;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > c->max_payload) chunk = c->max_payload;
        if (send_msg(c, CMD_WRTE, local, remote, data + off, (uint32_t)chunk) != 0) return -1;
        /* Esperar el OKAY de ese WRTE. */
        uint8_t payload[ADB_MAX_PAYLOAD];
        adb_msg m;
        if (recv_msg(c, &m, payload, USB_TIMEOUT_MS) != 0) return -1;
        if (m.command != CMD_OKAY || m.arg0 != remote || m.arg1 != local) return -1;
        off += chunk;
    }
    return (int)len;
}

int adb_read(adb_conn *c, int channel, uint8_t *buf, size_t cap, int timeout_ms) {
    if (channel < 0 || channel >= MAX_CHANNELS || !c->ch[channel].in_use) return -1;
    if (c->ch[channel].pending_len > 0) {
        int n = c->ch[channel].pending_len < (int)cap ? c->ch[channel].pending_len : (int)cap;
        memcpy(buf, c->ch[channel].pending, (size_t)n);
        if (n < c->ch[channel].pending_len)
            memmove(c->ch[channel].pending, c->ch[channel].pending + n,
                    (size_t)(c->ch[channel].pending_len - n));
        c->ch[channel].pending_len -= n;
        return n;
    }
    uint8_t payload[ADB_MAX_PAYLOAD];
    adb_msg m;
    for (;;) {
        if (recv_msg(c, &m, payload, timeout_ms) != 0) return -1;
        if (m.command == CMD_WRTE) {
            int idx = find_channel(c, m.arg1);
            if (idx < 0) continue;
            /* OKAY de vuelta. */
            send_msg(c, CMD_OKAY, c->ch[idx].local_id, c->ch[idx].remote_id, NULL, 0);
            if (idx == channel) {
                int n = (int)m.data_length < (int)cap ? (int)m.data_length : (int)cap;
                memcpy(buf, payload, (size_t)n);
                if (n < (int)m.data_length) {
                    memcpy(c->ch[idx].pending, payload + n, m.data_length - (uint32_t)n);
                    c->ch[idx].pending_len = (int)m.data_length - n;
                }
                return n;
            }
            /* Para otro canal: guardarlo. */
            if (m.data_length <= ADB_MAX_PAYLOAD) {
                memcpy(c->ch[idx].pending, payload, m.data_length);
                c->ch[idx].pending_len = (int)m.data_length;
            }
            continue;
        }
        if (m.command == CMD_CLSE) {
            int idx = find_channel(c, m.arg1);
            if (idx >= 0) c->ch[idx].in_use = 0;
            if (idx == channel) return -1;
            continue;
        }
    }
}

void adb_close_channel(adb_conn *c, int channel) {
    if (channel < 0 || channel >= MAX_CHANNELS || !c->ch[channel].in_use) return;
    send_msg(c, CMD_CLSE, c->ch[channel].local_id, c->ch[channel].remote_id, NULL, 0);
    c->ch[channel].in_use = 0;
}

int adb_channel_open(adb_conn *c, int channel) {
    if (!c || channel < 0 || channel >= MAX_CHANNELS) return 0;
    return c->ch[channel].in_use ? 1 : 0;
}

/* ---- SYNC (subir archivos) ---- */
static int sync_send(adb_conn *c, int channel, const char *id, const uint8_t *data, uint32_t len) {
    uint8_t hdr[8];
    memcpy(hdr, id, 4);
    put32le(hdr + 4, len);
    if (adb_write(c, channel, hdr, 8) < 0) return -1;
    if (len > 0 && adb_write(c, channel, data, len) < 0) return -1;
    return 0;
}

int adb_push_file(adb_conn *c, const char *local_path, const char *remote_path) {
    FILE *f = fopen(local_path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 0) { fclose(f); return -1; }

    int ch = adb_open(c, "sync:");
    if (ch < 0) { fclose(f); return -1; }

    /* SEND: "SEND" + path + modo (0644). El path va como "ruta,0644". */
    char send_arg[512];
    snprintf(send_arg, sizeof(send_arg), "%s,0644", remote_path);
    if (sync_send(c, ch, "SEND", (const uint8_t *)send_arg, (uint32_t)strlen(send_arg)) != 0) {
        adb_close_channel(c, ch); fclose(f); return -1;
    }
    uint8_t buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        if (sync_send(c, ch, "DATA", buf, (uint32_t)n) != 0) {
            adb_close_channel(c, ch); fclose(f); return -1;
        }
    }
    fclose(f);
    /* DONE: tamaño + mtime (0). */
    uint8_t done[8];
    put32le(done + 0, (uint32_t)size);
    put32le(done + 4, 0);
    if (sync_send(c, ch, "DONE", done, 8) != 0) {
        adb_close_channel(c, ch); return -1;
    }
    /* Respuesta: "OKAY" + 4 bytes, o "FAIL" + mensaje. */
    uint8_t resp[512];
    int r = adb_read(c, ch, resp, sizeof(resp), USB_TIMEOUT_MS);
    adb_close_channel(c, ch);
    if (r < 8 || memcmp(resp, "OKAY", 4) != 0) return -1;
    return 0;
}

void adb_disconnect(adb_conn *c) {
    if (!c) return;
    for (int i = 0; i < MAX_CHANNELS; i++)
        if (c->ch[i].in_use)
            send_msg(c, CMD_CLSE, c->ch[i].local_id, c->ch[i].remote_id, NULL, 0);
    if (c->use_tcp) {
        if (c->sock != INVALID_SOCKET) closesocket(c->sock);
        free(c);
        return;
    }
    libusb_close(c->handle);
    free(c);
    if (--g_usb_refs == 0) {
        libusb_exit(g_usb);
        g_usb = NULL;
    }
}
