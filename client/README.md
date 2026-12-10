# Cliente Windows

C11, SDL3 + FFmpeg + libusb. Mismo toolchain que Pantalla Espejo 1.x.

## Compilar (cross, desde Linux)

```sh
# Desde la raíz del proyecto:
./build_client.sh [nombre-del-exe] [console]
#   console: sin -mwindows, para que se vea la salida (pruebas).
# Toolchain: llvm-mingw; dependencias en tools/:
#   SDL 3.4.18, FFmpeg (BtbN shared), libusb 1.0.30
```

## Estado

- **M1**: esqueleto que compila y arranca (sin teléfono todavía).
  (Hecho 1 dic 2026.)
- **M2**: ADB en proceso (`adb.c` + `rsa.c`). Transporte USB con libusb,
  CNXN, AUTH con firma RSA propia (verificada byte a byte contra OpenSSL),
  OPEN/WRTE/OKAY/CLSE y SYNC para subir archivos. Prueba:
  `PantallaEspejo-2-M2-test.exe` lista el teléfono, conecta sin `adb.exe`
  y ejecuta un `echo` en el teléfono. (Hecho 1 dic 2026; pendiente la
  prueba de David en su PC.)
- **M3**: vídeo (`video.c`): FFmpeg (H.264/H.265 por software) + SDL3,
  ventana que se ajusta al tamaño del vídeo y título con marca/modelo
  (INFO). `main.c` ya hace el flujo completo: conecta, sube el .jar,
  arranca el servidor, reenvía el socket, manda CONFIG y lee tramas.
  (Hecho 1 dic 2026; pendiente la prueba de David en su PC.)
- **M4**: audio (`audio.c`): decodificador Opus de FFmpeg + SDL3
  (48 kHz, estéreo, s16). (Hecho 1 dic 2026; pendiente la prueba de
  David en su PC.)
- **M5**: control (`control.c`): ratón (clic/arrastrar/scroll) y
  teclado (teclas especiales + texto) de SDL a tramas CONTROL; el lector
  de tramas usa timeout corto para no bloquear el control. (Hecho
  1 dic 2026; pendiente la prueba de David en su PC.)
- **M6**: grabación (`record.c`): MP4 con libavformat (Annex B a AVCC,
  avcC/hvcC del primer keyframe, OpusHead; en Vídeos). Hecho 1 dic 2026;
  pendiente la prueba de David en su PC.
- **M6**: menú en la ventana SDL (`menu.c`): barra Win32 con
  SDL_SetWindowsMessageHook; opciones en vivo (ventana, grabar) y
  reinicio de sesión para las de vídeo/audio; guarda el .ini. (Hecho
  1 dic 2026; pendiente la prueba de David en su PC.)
- **M6**: WiFi (`adb.c`): transporte ADB por TCP (`adb_connect_tcp`,
  `adb_tcpip` para activar el modo TCP por USB; vuelta a USB si falla).
  Hecho 1 dic 2026; pendiente la prueba de David en su PC.
- **M7**: empaquetado. Pendiente.
