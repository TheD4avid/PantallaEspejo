/* RSA (firma PKCS#1 v1.5 con SHA-1) + SHA-1, sin dependencias.
 * Se usa para la autenticación ADB: el teléfono manda un token de 20 bytes
 * y el cliente lo firma con su clave privada (%USERPROFILE%\.android\adbkey,
 * formato PEM PKCS#8). Implementación propia con multiplicación de
 * Montgomery (sin divisiones grandes) para no depender de OpenSSL.
 */
#ifndef PANTALLA_RSA_H
#define PANTALLA_RSA_H

#include <stdint.h>
#include <stddef.h>

/* SHA-1: 20 bytes de salida. */
void pe_sha1(const uint8_t *data, size_t len, uint8_t out[20]);

/* Firma un token ADB (20 bytes) con la clave PEM dada.
 * sig debe tener al menos 512 bytes; sig_len devuelve el tamaño real
 * (igual al tamaño del módulo, típicamente 256 para RSA-2048).
 * Devuelve 0 si va bien, -1 si no se pudo leer/firmar la clave. */
int pe_rsa_sign_file(const char *pem_path, const uint8_t token[20],
                     uint8_t *sig, size_t *sig_len);

#endif
