# Servidor Android

Java, sin dependencias externas. Se compila a un `.jar` (dex) que la PC
sube al teléfono y arranca con `app_process`.

## Compilar

```sh
# Desde la raíz del proyecto (sin Gradle: javac + d8):
./build_server.sh
# El .jar resultante va a dist/PantallaEspejo-server.jar y la PC lo sube
# a /data/local/tmp/pantalla-espejo-server.jar
```

El SDK vive en `tools/android-sdk` (plataforma android-34,
build-tools 34.0.0) y el JDK 17 en `tools/jdk-17.0.21.1+2`.

## Captura de vídeo

Sin MediaProjection ni permiso del usuario: el servidor corre como
`shell` y crea una pantalla virtual con `DisplayManager` (plan A) o con
`SurfaceControl` (plan B), que alimenta el Surface del encoder
(MediaCodec H.264/H.265). Al rotar el teléfono, un listener reinicia la
captura con el nuevo tamaño.

## Estado

- **M1**: esqueleto (protocolo, arranque, estructura de captura).
- **M3**: captura por pantalla virtual + MediaCodec (vídeo). Hecho.
- **M4**: AudioPlaybackCapture + Opus (audio). Hecho 1 dic 2026:
  captura por AudioPolicy/AudioMix (sin MediaProjection), Opus 128 kbps.
- **M5**: ControlHandler (control). Hecho 1 dic 2026: inyección de
  toques/teclas/texto/scroll con InputManager (API oculta, vía
  reflexión); requiere "Depuración USB (ajustes de seguridad)".
