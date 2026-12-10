# Arquitectura — Pantalla Espejo 2.0

## Idea en una frase

Un solo proceso en la PC (`Pantalla Espejo.exe`) que habla **USB directo**
con el teléfono: lanza un servidor pequeño en el teléfono, y por un solo
canal recibe vídeo y audio, y manda control (toques, teclas, texto).

## Componentes

```
┌──────────────────────────── PC (Windows) ────────────────────────────┐
│ Pantalla Espejo.exe (un solo proceso, C)                            │
│ ┌────────────┐ ┌──────────┐ ┌─────────┐ ┌────────┐ ┌─────────────┐ │
│ │ UI + menú  │ │ Vídeo    │ │ Audio   │ │ Control│ │ USB / ADB   │ │
│ │ (Win32)    │ │ FFmpeg + │ │ Opus +  │ │ teclado│ │ protocolo   │ │
│ │ config .ini│ │ SDL3     │ │ WASAPI  │ │ ratón  │ │ en proceso  │ │
│ └────────────┘ └──────────┘ └─────────┘ └────────┘ └─────────────┘ │
└──────────────────────────────┬──────────────────────────────────────┘
                               │ USB (protocolo ADB, sin adb.exe)
                               │ un solo socket reenviado
┌──────────────────────────────┴──────────────────────────────────────┐
│ Teléfono (Android) — servidor (Java, ~1 archivo .jar)               │
│ ┌──────────────┐ ┌──────────────┐ ┌──────────────┐ ┌─────────────┐ │
│ │ MediaProjection│ │ MediaCodec   │ │ AudioPlayback│ │ Control     │ │
│ │ (captura)    │ │ H.264/H.265  │ │ Capture+Opus │ │ inyección   │ │
│ └──────────────┘ └──────────────┘ └──────────────┘ └─────────────┘ │
└─────────────────────────────────────────────────────────────────────┘
```

## Por qué así

- **Sin `adb.exe`**: el cliente implementa el protocolo ADB (host) sobre
  libusb. Menos procesos, menos fallos de "servidor adb bloqueado", y el
  `.exe` único no necesita llevar `adb.exe` ni sus DLLs.
- **Un solo canal**: vídeo, audio y control van por el mismo socket (con
  tramas). scrcpy usa un socket por flujo; aquí uno solo simplifica el
  reenvío y el código.
- **Menú nativo desde el día uno**: la ventana del espejo es nuestra
  (SDL3 + Win32), así que el menú es parte de ella, como en la 1.2.
- **Mismo preset que la 1.2**: 1080p, 60 fps, 12 Mbps, Opus 128k. El
  hardware hace el trabajo pesado igual que antes.

## Arranque (secuencia)

1. El cliente enumera dispositivos USB (libusb) y busca un Android con
   depuración USB (interfaz ADB, clase 255, subclase 66, protocolo 1).
2. Cliente ADB: `CNXN` (connect) con la clave RSA del host
   (`%USERPROFILE%\.android\adbkey`); el teléfono muestra el diálogo de
   autorización la primera vez.
3. El cliente sube el servidor al teléfono (`SYNC SEND` a
   `/data/local/tmp/pantalla-espejo-server.jar`, o lo deja ya instalado) y
   lo arranca con `shell:CLASSPATH=... app_process / com.pantallaespejo.Server`
   (igual que hace scrcpy con su servidor).
4. El servidor abre un socket local (`localabstract:pantalla-espejo`) y
   espera; el cliente hace `forward` de un socket TCP local a ese socket
   abstracto y conecta.
5. El cliente manda la configuración (resolución, fps, códec, bitrate,
   audio) en el primer mensaje; el servidor arranca la captura y empieza
   a mandar vídeo y audio. El control fluye en sentido contrario.

## Protocolo de red v1 (ver docs/PROTOCOLO.md)

Tramas con cabecera de 5 bytes: `tipo (1) + longitud (4, big-endian)` +
cuerpo. Tipos:

| Tipo | Dirección | Contenido |
| --- | --- | --- |
| `0x01` CONFIG | PC → teléfono | resolución máx, fps, códec, bitrate, audio on/off, códec audio |
| `0x02` VIDEO | teléfono → PC | paquete H.264/H.265 (Annex B) con PTS |
| `0x03` AUDIO | teléfono → PC | paquete Opus con PTS |
| `0x04` CONTROL | PC → teléfono | toque, tecla, texto, scroll, botón |
| `0x05` INFO | teléfono → PC | marca, modelo, resolución real, fps |
| `0x06` PING/PONG | ambos | latido, 1 byte |
| `0x07` ERROR | teléfono → PC | código + mensaje |

El vídeo va en Annex B (con SPS/PPS al inicio y en cada keyframe) para
que FFmpeg lo decodifique sin estado previo. El audio es Opus a 48 kHz.

## Captura en el teléfono

- **Vídeo**: `MediaProjection` + `VirtualDisplay` + `MediaCodec` (encoder
  `video/avc` o `video/hevc`). La proyección se obtiene con el token del
  sistema (el servidor corre como `shell`, con el mismo mecanismo que usa
  scrcpy: `MediaProjectionManager.createProjection` con el UID shell).
  La primera vez Android pide permiso en el teléfono; después queda
  concedido mientras el servidor corre.
- **Audio**: `AudioPlaybackCapture` (API 29+) sobre la misma proyección,
  codificado a Opus. Sin proyección de audio no hay espejo de audio.
- **Control**: inyección con `InputManager` (shell tiene permiso), igual
  que scrcpy. Coordenadas normalizadas a la resolución real.

## Cliente (PC)

- **Lenguaje**: C11, mismo toolchain que la 1.x (llvm-mingw, meson,
  ninja). Dependencias: SDL3 (ventana/render), FFmpeg (decodificación
  H.264/H.265 + Opus), libusb (USB), y nada más.
- **Ventana**: SDL3, render D3D11VA (decodificación por hardware).
- **UI**: Win32 nativa encima de la ventana SDL (menú + configurador),
  como la 1.2. La configuración vive en `%APPDATA%\Pantalla Espejo\`
  y es compatible con la 1.x.
- **Audio**: Opus → PCM → WASAPI (o SDL audio, más simple; se decide en M4).

## Decisiones que se pueden cambiar

- Si el ADB en proceso se complica, el plan B es usar `adb.exe` como
  proceso hijo (como la 1.x) y migrar después. El protocolo propio no cambia.
- Si `AudioPlaybackCapture` no da la calidad esperada, el plan B es
  `MediaRecorder.AudioSource.REMOTE_SUBMIX` (necesita ser app de sistema;
  no va) o capturar solo con la proyección (lo normal).
- El transporte WiFi es el mismo protocolo sobre TCP directo al puerto
  5555 del teléfono (sin USB), se añade en M6.

## Hitos y cómo se prueban

Cada hito se prueba en un POCO F6 Pro real (David) antes de seguir:

- **M1** — Repo, esta arquitectura, protocolo y esqueletos. Prueba: el
  cliente compila para Windows y el servidor compila con el SDK.
  (Hecho 1 dic 2026: cliente compila limpio para Windows, sin avisos.)
- **M2** — ADB en proceso: `adb devices` propio, subir y arrancar el
  servidor, reenviar el socket. Prueba: el cliente lista el teléfono y
  el servidor responde PING. (Hecho 1 dic 2026: transporte USB con
  libusb 1.0.30, framing ADB, CNXN, AUTH con firma RSA propia
  —verificada byte a byte contra OpenSSL—, OPEN/WRTE/OKAY/CLSE y SYNC
  para subir archivos. Pendiente: que David corra la prueba
  `PantallaEspejo-2-M2-test` en su PC con el teléfono conectado.)
- **M3** — Vídeo: captura + MediaCodec + decodificación + ventana.
  Prueba: se ve la pantalla del teléfono a 1080p60 en la PC.
  (Hecho 1 dic 2026: la captura NO usa MediaProjection — scrcpy tampoco:
  usa una pantalla virtual de DisplayManager, con plan B por
  SurfaceControl, que funciona como `shell` sin pedir permiso al
  usuario. Servidor .jar compilado con javac + d8 (JDK 17, plataforma
  android-34, build-tools 34.0.0; el SDK se instaló a mano porque
  sdkmanager no pasa por el proxy de la VM); cliente con FFmpeg
  (decodifica H.264/H.265 por software) + SDL3. Prueba
  `PantallaEspejo-2-M3-test` entregada; pendiente que David la corra en
  su PC con el teléfono conectado y reporte si se ve el espejo.)
- **M4** — Audio: captura + Opus + reproducción. Prueba: se oye el
  teléfono en la PC (y con `--audio-dup` también en el teléfono).
  (Hecho 1 dic 2026 ~07:34: la captura NO usa MediaProjection — scrcpy
  tampoco: usa la API oculta AudioPolicy/AudioMix (Android 13+), que
  funciona como `shell`; ruta LOOP_BACK (espejo, no suena en el
  teléfono) o LOOP_BACK_RENDER (dup, suena también). PCM 48 kHz estéreo
  → Opus 128 kbps por MediaCodec; cliente con FFmpeg (decodificador
  Opus) + SDL3. Prueba `PantallaEspejo-2-M4-test` entregada; pendiente
  que David la corra y reporte si se oye el audio del teléfono en la
  PC. AAC queda pendiente: por ahora solo Opus.)
- **M5** — Control: toque, teclas, texto, scroll; INFO con marca/modelo.
  (Hecho 1 dic 2026 ~07:40: inyección con InputManager (API oculta, como
  `shell`); coordenadas normalizadas 0..65535 escaladas a la resolución
  real; el cliente lee tramas con timeout corto para no bloquear el
  control. Prueba `PantallaEspejo-2-M5-test` entregada; pendiente que
  David la corra y reporte si el clic/teclado mueven el teléfono.)
  Prueba: se controla el teléfono desde la PC y el título muestra el modelo.
- **M6** — Menú/configuración integrados (se porta el configurador 1.2),
  grabación MP4, WiFi. Prueba: mismas opciones que la 1.2. (En curso:
  configurador 2.0 portado 1 dic 2026 — ventana con menús, .ini
  compatible con la 1.x, bandeja, inicio automático y detección del
  dispositivo con `--list-devices` del cliente (sin adb.exe); grabación
  MP4 hecha 1 dic 2026 (`record.c`, avcC/hvcC verificados con test
  sintético); menú dentro de la ventana SDL hecho 1 dic 2026 (`menu.c`,
  barra Win32 con SDL_SetWindowsMessageHook, opciones en vivo y
  reinicio de sesión para las de vídeo/audio); WiFi hecho 1 dic 2026
  (transporte ADB por TCP en `adb.c`: `adb_connect_tcp` + `adb_tcpip`,
  con activación del modo TCP por USB si hace falta y vuelta a USB si
  falla). M6 completo; prueba `PantallaEspejo-2-M6-dev.zip` (SHA-256
  7c56382b..., 61 MB).)
- **M7** — Empaquetado (.exe único, ZIP, instalador NSIS), docs y envío
  a Microsoft. Prueba: instalar y usar sin scrcpy ni adb.exe en la PC.
  (Hecho 1 dic 2026: `.exe` único SFX con el configurador como entrada,
  ZIP y Setup-2.0 NSIS, los tres verificados. El envío a Microsoft
  necesita la cuenta de David y se hace por versión, como en la 1.x.)
