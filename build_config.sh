#!/bin/bash
# Compila el configurador Win32 de Pantalla Espejo 2.0 (launcher/).
# Uso: ./build_config.sh [nombre-del-exe]
#   Por defecto: dist/PantallaEspejo-config.exe (GUI, con icono).
set -e
cd "$(dirname "$0")"
OUT="${1:-PantallaEspejo-config.exe}"
export PATH="$HOME/llvm-mingw/bin:$PATH"
mkdir -p dist
cd launcher
x86_64-w64-mingw32-windres app.rc -O coff -o app.res
x86_64-w64-mingw32-gcc -O2 -Wall -s -mwindows \
    -o "../dist/$OUT" PantallaEspejo.c app.res
echo "Listo: dist/$OUT ($(du -h "../dist/$OUT" | cut -f1))"
