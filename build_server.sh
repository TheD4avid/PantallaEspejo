#!/bin/bash
# Compila el servidor Android de Pantalla Espejo 2.0.
# Uso: ./build_server.sh
# Salida: dist/PantallaEspejo-server.jar (contiene classes.dex)
# No usa Gradle: javac contra android.jar + d8, que es todo lo que
# necesita un servidor que corre con app_process (sin recursos ni UI).
set -e
cd "$(dirname "$0")"
SDK="$HOME/workspace/pantalla-espejo-2/tools/android-sdk"
JDK="$HOME/workspace/pantalla-espejo-2/tools/jdk-17.0.21.1+2"
ANDROID_JAR="$SDK/platforms/android-34/android.jar"
D8="$SDK/build-tools/34.0.0/d8"
[ -f "$ANDROID_JAR" ] || { echo "Falta android.jar: instala la plataforma android-34"; exit 1; }
[ -x "$D8" ] || { echo "Falta d8: instala build-tools 34.0.0"; exit 1; }

rm -rf build dist/PantallaEspejo-server.jar dist/dex
mkdir -p build/classes dist
export PATH="$JDK/bin:$PATH" # d8 es un script que llama a `java`
find server/src -name '*.java' > build/sources.txt
echo "Compilando $(wc -l < build/sources.txt) archivos Java..."
"$JDK/bin/javac" -source 17 -target 17 -nowarn -encoding UTF-8 \
    -cp "$ANDROID_JAR" -d build/classes @build/sources.txt
echo "Dexando con d8..."
(cd build/classes && "$JDK/bin/jar" cf ../app.jar .)
mkdir -p dist/dex
"$D8" --release --output dist/dex \
    --lib "$ANDROID_JAR" --min-api 21 build/app.jar
cd dist/dex
"$JDK/bin/jar" cf ../PantallaEspejo-server.jar classes.dex
cd ../..
rm -rf dist/dex
echo "Listo: dist/PantallaEspejo-server.jar ($(du -h dist/PantallaEspejo-server.jar | cut -f1))"
"$JDK/bin/jar" tf dist/PantallaEspejo-server.jar
