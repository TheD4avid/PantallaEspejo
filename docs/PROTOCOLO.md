# Protocolo v1 — Pantalla Espejo 2.0

Un solo socket (TCP sobre el reenvío ADB, o TCP directo en WiFi). Todo son
tramas: cabecera fija + cuerpo. Sin dependencias: el protocolo no sabe nada
de ADB, USB ni WiFi; solo del socket.

## Trama

```
+--------+-----------+-----------+
| tipo   | longitud  | cuerpo    |
| 1 byte | 4 bytes   | N bytes   |
|        | big-endian|           |
+--------+-----------+-----------+
```

- `tipo`: ver tabla. Valores `0x00` y `0x08-0xFF` reservados.
- `longitud`: bytes del cuerpo (sin cabecera). Máximo 16 MiB por trama.
- El receptor lee la cabecera, luego el cuerpo exacto. Si el socket se
  cierra a mitad de trama, se descarta y se cierra la sesión.

## Mensajes

### 0x01 CONFIG (PC → teléfono, primer mensaje)

```
res_max      u16  // lado largo máximo del vídeo (2400 = 1080p en el POCO)
max_fps      u8   // 60 o 30
codec        u8   // 1 = H.264, 2 = H.265
bitrate      u32  // bits por segundo (12000000)
audio_mode   u8   // 0 = sin audio, 1 = espejo a PC, 2 = también en teléfono
audio_codec  u8   // 1 = Opus, 2 = AAC
flags        u8   // bit 0 = apagar pantalla, bit 1 = mantener despierto
reservado    u8   // 0
```

El servidor responde con `0x05 INFO` y arranca la captura.

### 0x02 VIDEO (teléfono → PC)

```
pts_us       u64  // microsegundos, reloj del servidor
keyframe     u8   // 1 = keyframe (lleva SPS/PPS delante)
data         ...  // H.264/H.265 Annex B (con start codes 00 00 00 01)
```

El primer paquete es siempre un keyframe con SPS/PPS. El cliente puede
unirse en cualquier keyframe.

### 0x03 AUDIO (teléfono → PC)

```
pts_us       u64
data         ...  // Opus, 48 kHz, estéreo, un frame por trama
```

### 0x04 CONTROL (PC → teléfono)

```
action       u8   // 1 = toque abajo, 2 = toque arriba, 3 = mover,
             // 4 = tecla, 5 = texto, 6 = scroll, 7 = botón (atrás/home)
x            u16  // 0..65535, normalizado a la resolución real
y            u16
keycode      u8   // solo para action 4 (código Android) y action 7
             // (1 = atrás, 2 = inicio, 3 = recientes)
text         ...  // solo para action 5 (UTF-8)
scroll_dx    i16  // solo para action 6
scroll_dy    i16
```

### 0x05 INFO (teléfono → PC)

```
marca        string (UTF-8, con longitud u8 delante)
modelo       string
ancho_real   u16
alto_real    u16
fps_real     u8
```

Se manda una vez al arrancar y cada vez que cambia la rotación.

### 0x06 PING / PONG (ambos)

Cuerpo vacío. El que recibe un PING responde un PONG. Si no llega PONG
en 5 s, se considera caído el canal.

### 0x07 ERROR (teléfono → PC)

```
codigo       u8   // 1 = sin permiso de proyección, 2 = códec no soportado,
             // 3 = audio no disponible, 4 = error interno
mensaje      string (UTF-8)
```

## Notas

- No hay compresión ni cifrado en v1 (el USB es local y de confianza).
- El vídeo es Annex B para que FFmpeg lo decodifique sin estado previo;
  en v2 se podrá pasar a AVCC si hace falta.
- La versión del protocolo se negocia en CONFIG (el servidor rechaza
  con ERROR si no la soporta).
