# MMDVMHost-ESP32 — variante LITE (ESP32 clásico)

Variante **aditiva** del firmware para placas **ESP32 clásicas** (WROOM/WROVER, p. ej. DevKit v1),
sin PSRAM. No modifica la build full para ESP32-S3: se construye por separado.

## Objetivo

Un **hotspot MMDVM** completo —módem MMDVM ↔ reflector/servidor— con **todos los modos**
(DMR, YSF, P25, NXDN, D-Star, M17), corriendo en cualquier ESP32 sencillo.

Lo único que se quita respecto a la full es la **"radio de red" desde el navegador**
(hablar/escuchar desde el móvil con el micrófono), que es lo que obliga a HTTPS + PSRAM.

## Por qué cabe en un ESP32 clásico

- El **core de MMDVMHost** (`components/mmdvmhost/`) **no usa PSRAM**: los controladores de
  modo y su FEC ya viven en RAM interna, también en el S3.
- El S3 y el ESP32 clásico tienen **RAM interna parecida (~512 KB)**; la ventaja del S3 es la
  PSRAM, que en este proyecto la gasta sólo la radio de navegador —lo que aquí se elimina.
- Quitar la radio de navegador libera además **~160 KB de flash** (`voz.wasm.gz` ≈ 145 KB,
  `voz.js`, `escuchar.html`, `listas.gz`).

## Qué se mantiene y qué se quita

| Se mantiene | Se quita |
|---|---|
| MMDVMHost core con **todos los modos** | Radio de navegador (parte web de `listen.cpp`, audio por WS) |
| `modem.cpp` (módem MMDVM por **UART**) | `voz.wasm/js`, `escuchar.html`, `listas.gz` |
| Puente `listen.cpp` (hub / p25 / aux) | `tls.cpp` + servidor **HTTPS** (el panel va por HTTP) |
| `net.cpp`, `names.cpp` (IDs DMR) | DAPNET/busca si dependen de lo anterior |
| **Dashboard** (panel de HP3ICC, HTTP) | Módem por **USB host** (no existe en el ESP32 clásico) |

## Mecanismo de build (aditivo)

- `sdkconfig.lite` — target `esp32`, `SPIRAM=n`, servidor HTTPS off, `MMDVM_LITE=y`.
- Opción Kconfig `MMDVM_LITE` para las guardas de código y de `CMakeLists`.
- `main/CMakeLists.txt` intercambia la lista de fuentes/EMBED según `MMDVM_LITE`.
- `compilar.sh lite` compone `sdkconfig.defaults;sdkconfig.lite` y fija `IDF_TARGET=esp32`.

La build full para S3 **no cambia**.

## Memoria: estrategia de-PSRAM

En los ficheros que quedan, las reservas con `MALLOC_CAP_SPIRAM` pasan por una macro
`MMDVM_CAP` que es `MALLOC_CAP_SPIRAM` en full y `MALLOC_CAP_INTERNAL` en lite
(comportamiento del full idéntico). Los stacks de las tareas puente (`hubTask`, `p25Task`,
`auxTask`) se crean en RAM interna en lite.

## Cómo se valida

El firmware imprime cada 10 s por serie: `### ... ram=<libre interna> min=<mínimo> ...`.
Ése es el medidor: tras el primer arranque en el DevKit se confirma que todos los modos
caben con margen. Si no, plan B: recortar los modos menos usados.

## Hardware

- Placa: cualquier **ESP32 clásico** con 4 MB de flash (particiones ya son de 4 MB).
- Módem: una placa **MMDVM** (tipo MMDVM_HS / ADF7021) conectada por **UART/pines**
  (el ESP32 clásico no tiene USB host).
- El AMBE3000 **no interviene**: el hotspot pasa las tramas AMBE+2 tal cual.

## Licencia y colaboración

GPL v2, como el proyecto original (es un port de MMDVMHost). No contiene código de
WalkieFleet ni nada privado. El panel está basado en
[`hp3icc/mmdvmhost-dashboard`](https://github.com/hp3icc/mmdvmhost-dashboard).
Objetivo: si la variante queda bien, enviar PR al proyecto original para que su flasher
ofrezca dos firmwares — **full (S3)** y **lite (ESP32 legacy)**.
