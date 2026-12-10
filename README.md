# Pantalla Espejo 2.0

Duplicación de pantalla para el **POCO F6 Pro** en Windows, **escrita desde
cero**: servidor propio en el teléfono (Java/Android) y cliente propio en la
PC (C/Windows). Sin scrcpy, sin `adb.exe`, sin procesos separados: un solo
proceso en la PC que habla USB directo con el teléfono.

> **Gracias a Romain Vimont y al equipo de Genymobile**, que crearon scrcpy.
> Pantalla Espejo 1.x se construyó sobre su trabajo; esta versión 2.0 es un
> motor propio, pero sin scrcpy no existiría ni la idea ni el punto de
> referencia. Licencia Apache 2.0.

## Qué hace

Lo mismo que Pantalla Espejo 1.2, con el mismo preset para el POCO F6 Pro:

- **1080p** (1080 × 2400 en vertical / 2400 × 1080 en horizontal), **60 fps**
- Audio del teléfono espejado a la PC (Opus, 128 kbps)
- H.264 a 12 Mbps (H.265 opcional), decodificación por hardware D3D11VA
- Menú integrado en la propia ventana del espejo (Vídeo, Audio, Ventana,
  Conexión, Control, Grabar) y en la bandeja del sistema
- Configuración persistente en `%APPDATA%\Pantalla Espejo\` (compatible
  con la 1.x: tus ajustes se conservan)
- Conexión por USB y por WiFi, grabación en MP4, control por teclado y ratón

## Por qué desde cero

La 1.x usa el motor de scrcpy (tres procesos: configurador + `scrcpy.exe` +
`adb.exe`). Esta versión une todo en un solo proceso: el cliente habla el
protocolo ADB directamente por USB (sin `adb.exe`), lanza el servidor en el
teléfono y recibe vídeo y audio por un solo canal. El menú es parte de la
app desde el principio, no un añadido.

Honestidad: el trabajo pesado lo sigue haciendo el hardware (el teléfono
codifica con MediaCodec, la PC decodifica con su GPU). Lo que se gana es
arquitectura: menos procesos, menos sobrecarga, control total del código y
nada de depender de las versiones de scrcpy.

## Estructura

```
server/   Servidor Android (Java): captura de pantalla, vídeo, audio, control
client/   Cliente Windows (C): USB (protocolo ADB), vídeo, audio, ventana, menú
docs/     Documentación: arquitectura, protocolo, hitos
```

- [ARQUITECTURA.md](docs/ARQUITECTURA.md): diseño, protocolo de red y plan
- [docs/PROTOCOLO.md](docs/PROTOCOLO.md): especificación del protocolo v1

## Estado

Proyecto en hitos. Cada hito se prueba en un POCO F6 Pro real antes de
seguir al siguiente:

- **M1** — Repo, arquitectura, protocolo y esqueletos (este hito)
- **M2** — Cliente ADB en proceso: conectar, lanzar el servidor, reenviar
- **M3** — Servidor Android: captura + vídeo, primer espejo en la PC
- **M4** — Audio espejo (captura + Opus + reproducción)
- **M5** — Control táctil/teclado + info del dispositivo (modelo en el título)
- **M6** — Menú/configuración integrados (configurador 2.0 portado: misma
  ventana, menús y .ini que la 1.2), grabación MP4, menú en la ventana SDL,
  WiFi (TCP). Hecho 1 dic 2026.
- **M7** — Empaquetado (.exe único, ZIP, instalador), docs y envío a
  Microsoft. Hecho 1 dic 2026 (empaquetado; el envío a Microsoft
  necesita la cuenta de David y se hace por versión).

## Instalar y usar

1. Descarga **Pantalla Espejo.exe** (un solo archivo) o el instalador
   **Pantalla Espejo-Setup-2.0.exe** (instala en `C:\Program Files\Pantalla Espejo`).
2. Conecta el POCO F6 Pro por USB con la depuración USB activada
   (y "Depuración USB (ajustes de seguridad)" para el control).
3. Abre la app: la primera vez elige tus ajustes y pulsa **Iniciar**;
   después el espejo arranca solo. El menú está en la ventana del
   espejo y en el icono de la bandeja (junto al reloj).
4. Para WiFi: Conexión > Por WiFi y pon la IP del teléfono (la primera
   vez lo activa por USB solo). Para grabar: Grabar > Grabar sesión;
   el MP4 queda en tu carpeta Vídeos.

Si SmartScreen avisa que el archivo "no se descarga habitualmente",
es el falso positivo habitual de los .exe autoextraíbles sin firma;
el archivo se envía a Microsoft Defender por cada versión nueva.

## Construir

- Cliente: `./build_client.sh [nombre] [console]` (llvm-mingw; SDL3, FFmpeg
  y libusb en `tools/`; ver `client/README.md`).
- Servidor: `./build_server.sh` (javac + d8, sin Gradle; ver `server/README.md`).
- Configurador: `./build_config.sh` (Win32, con icono; ver `launcher/`).
- Empaquetado: igual que la 1.x (SFX autoextraíble, ZIP, instalador NSIS).
