#!/bin/bash
# Compila la variante LITE para ESP32 clasico (sin PSRAM).
# NO afecta a compilar.sh (full S3): usa su propio directorio build-lite/.
# Resultado en build-lite/:
#   mmdvmhost-esp32-lite.bin          (actualizar por WiFi)
#   mmdvmhost-esp32-lite-completo.bin (grabar por serie desde 0x0)
set -e; cd "$(dirname "$0")"
B=build-lite; N=mmdvmhost-esp32-lite
mkdir -p $B/cache
docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp \
  -v "$PWD/$B/cache:/opt/esp/root_managed_components" -v "$PWD:/p" -w /p \
  espressif/idf:v5.5.7 sh -c \
  "idf.py -B $B -D IDF_TARGET=esp32 -D SDKCONFIG=$B/sdkconfig -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.lite' build && idf.py -B $B merge-bin -o $N-completo.bin"
cp $B/mmdvmhost-esp32.bin $B/$N.bin
echo "Listo: $B/$N.bin y $B/$N-completo.bin"
