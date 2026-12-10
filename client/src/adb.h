/* Cliente del protocolo ADB (host) en proceso — M2.
 *
 * Implementa el protocolo ADB sobre USB (libusb), sin adb.exe:
 *  - Enumerar dispositivos Android con depuración USB (interfaz ADB:
 *    clase 255, subclase 66, protocolo 1).
 *  - CNXN (connect) con la clave RSA del host (%USERPROFILE%\.android\adbkey).
 *  - AUTH: firma del token con RSA (ver rsa.h).
 *  - OPEN de un servicio (shell:, sync:, forward:), WRTE/OKAY/CLSE.
 *  - SYNC para subir archivos al teléfono (el servidor .jar).
 */
#ifndef PANTALLA_ADB_H
#define PANTALLA_ADB_H

#include <stdint.h>
#include <stddef.h>

#define ADB_VERSION 0x01000001u
#define ADB_MAX_PAYLOAD 4096u

typedef struct adb_device adb_device;
typedef struct adb_conn adb_conn;

struct adb_device {
    void *usb_dev; /* libusb_device* (referencia retenida) */
    char serial[128];
    uint16_t vid, pid;
    uint8_t bus, addr;
};

/* Lista dispositivos Android con depuración USB. Devuelve el número
 * (0 si no hay ninguno) y *out con la lista (liberar con adb_free_devices). */
int adb_list_devices(adb_device **out);
void adb_free_devices(adb_device *list, int n);

/* Abre el dispositivo y hace el handshake CNXN (+AUTH si hace falta).
 * key_path: clave privada RSA (PEM). Si es NULL, se usa
 * %USERPROFILE%\.android\adbkey.
 * Devuelve: 0 conectado, 1 el teléfono pidió autorización (acepta el
 * diálogo en el teléfono y vuelve a intentarlo), -1 error. */
int adb_connect(adb_device *dev, const char *key_path, adb_conn **out);

/* Conecta por TCP (WiFi) al puerto del teléfono (5555). Mismo contrato
 * de retorno que adb_connect. */
int adb_connect_tcp(const char *ip, int port, const char *key_path, adb_conn **out);

/* Pide al teléfono (por una conexión USB) que reinicie adbd en modo TCP
 * en el puerto. Devuelve 0 si el teléfono aceptó. */
int adb_tcpip(adb_conn *c, int port);

/* Abre un servicio ("shell:...", "sync:", "forward:...").
 * Devuelve el id local del canal, o -1. */
int adb_open(adb_conn *c, const char *service);

/* Escribe datos en un canal (espera el OKAY). Devuelve bytes o -1. */
int adb_write(adb_conn *c, int channel, const uint8_t *data, size_t len);

/* Lee datos de un canal (timeout en ms; 0 = esperar). Devuelve bytes o -1. */
int adb_read(adb_conn *c, int channel, uint8_t *buf, size_t cap, int timeout_ms);

/* Cierra un canal. */
void adb_close_channel(adb_conn *c, int channel);

/* Devuelve 1 si el canal sigue abierto, 0 si se cerró. */
int adb_channel_open(adb_conn *c, int channel);

/* Sube un archivo local al teléfono (SYNC SEND). Devuelve 0 o -1. */
int adb_push_file(adb_conn *c, const char *local_path, const char *remote_path);

/* Cierra la conexión y libera el dispositivo USB. */
void adb_disconnect(adb_conn *c);

#endif
