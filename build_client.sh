#!/bin/bash
# Compila el cliente Windows de Pantalla Espejo 2.0.
# Uso: ./build_client.sh [nombre-del-exe] [console]
#   console: sin -mwindows, para que se vea la salida en la consola
#   (útil para las pruebas; la app final es GUI).
set -e
cd "$(dirname "$0")"
OUT="${1:-PantallaEspejo-2.exe}"
WINFLAG="-mwindows"
[ "$2" = "console" ] && WINFLAG=""
SDL="$HOME/workspace/pantalla-espejo-2/tools/SDL3-3.4.18/x86_64-w64-mingw32"
USB="$HOME/workspace/pantalla-espejo-2/tools/libusb-1.0.30-mingw"
FF="$HOME/workspace/pantalla-espejo-2/tools/ffmpeg-master-latest-win64-gpl-shared"
export PATH="$HOME/llvm-mingw/bin:$PATH"
mkdir -p dist
x86_64-w64-mingw32-gcc -O2 -Wall \
    -I"$SDL/include" -I"$USB/include/libusb-1.0" -I"$USB/include" -I"$FF/include" \
    client/src/main.c client/src/adb.c client/src/rsa.c client/src/video.c \
    client/src/audio.c client/src/control.c client/src/record.c client/src/menu.c \
    -o "dist/$OUT" \
    -L"$SDL/lib" -L"$USB/lib" -L"$FF/lib" \
    -lSDL3 -lusb-1.0 -lavcodec -lavformat -lavutil -lws2_32 $WINFLAG
echo "Listo: dist/$OUT ($(du -h "dist/$OUT" | cut -f1))"
