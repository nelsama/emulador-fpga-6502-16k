# Emulador FPGA 6502 — Guía de uso

Emulador del computador **fpga-6502-16k** (Sipeed Tang Nano 9K, Gowin GW1NR-9)
para **desarrollar y depurar software** destinado a esa plataforma.

Emula el hardware real de forma fiel: CPU, memoria, UART, SD/SPI, timer, SID y
el Core de Vídeo. Además expone la pantalla y el estado interno por **HTTP**, de
modo que se puede inspeccionar lo que genera un programa sin usar capturas de
pantalla manuales — incluido por un agente de IA.

> **Documentos relacionados**
>
> - [`GUIA-AGENTES.md`](GUIA-AGENTES.md) — **para agentes de IA**: qué puede
>   ver el emulador, cómo capturarlo y qué trampas evitar.
> - [`PROCEDIMIENTOS.md`](PROCEDIMIENTOS.md) — cómo se midió y verificó cada
>   periférico, y las trampas encontradas.
> - [`RESTRICCIONES-SOFTWARE.md`](RESTRICCIONES-SOFTWARE.md) — lo que el
>   software **no** puede hacer si quiere seguir comunicándose con el emulador
>   (UART sin leer, tiempos del monitor, modo de teclado, 8.3...).
> - [`PUTTY-SETUP.md`](PUTTY-SETUP.md) — configuración del terminal.

---

## Índice

1. [Requisitos](#1-requisitos)
2. [Compilar](#2-compilar)
3. [Ejecutar](#3-ejecutar)
4. [Conectar el terminal](#4-conectar-el-terminal)
5. [Depuración por HTTP](#5-depuración-por-http)
6. [Variables de entorno](#6-variables-de-entorno)
7. [Herramientas de SD](#7-herramientas-de-sd)
8. [Mapa de memoria](#8-mapa-de-memoria)
9. [Cómo emula cada periférico](#9-cómo-emula-cada-periférico)
10. [Depurar un programa paso a paso](#10-depurar-un-programa-paso-a-paso)
11. [Solución de problemas](#11-solución-de-problemas)
12. [Estructura del proyecto](#12-estructura-del-proyecto)

---

## 1. Requisitos

| Componente | Versión | Notas |
|---|---|---|
| MSYS2 UCRT64 | — | Instalado en `C:\msys64` |
| g++ | ≥ 11 | Viene con MSYS2 UCRT64 |
| SDL2 | — | **Opcional pero recomendado** (audio + ventana) |

Instalación de SDL2:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-SDL2
```

El emulador funciona sin SDL2, pero sin ventana ni sonido.

---

## 2. Compilar

```bash
cd /d/Proyectos/EmuladorFpga6502
make -j4
```

Comprobación:

```bash
make info
# SDL2: 1 (1=audio/video habilitados)
# SDL2_PREFIX: C:/msys64/ucrt64
```

Si `SDL2: 0` y tienes el paquete instalado, es que `make` no encuentra la ruta;
el Makefile prueba `/ucrt64`, `C:/msys64/ucrt64` y `cygpath`. Fuerza la ruta con:

```bash
make SDL2_PREFIX=C:/msys64/ucrt64
```

`make` copia `SDL2.dll` junto al ejecutable automáticamente.

> **Ejecutarlo desde un agente o un entorno sandeado:** el emulador necesita
> red local (4000/8080), ventana SDL2 y audio. Dentro de un sandbox no funciona:
> hay que lanzarlo **fuera del sandbox** y desacoplado del shell. Detalles en
> [`GUIA-AGENTES.md`](GUIA-AGENTES.md#2-arranque-y-control).

Otros objetivos: `make run`, `make test`, `make clean`, `make rebuild`.

`make test` compila y ejecuta las pruebas del intérprete de terminal (no
necesitan SDL ni abrir la ventana, y tardan menos de un segundo).

### Llevarlo a otra máquina: `make dist`

Genera `dist/` con **todo lo necesario para ejecutar en otro Windows x64**, sin
MSYS2 ni instalar nada:

```bash
make dist
```

```
dist/
├── emulador.exe
├── SDL2.dll
├── libgcc_s_seh-1.dll
├── libstdc++-6.dll
├── libwinpthread-1.dll
├── tarjeta.img          (16 MB; si no existe, se avisa y se omite)
├── MANUAL.html          manual de uso, listo para abrir con doble clic
├── run.bat
├── run_debug.bat
└── rom/
    └── monitor.bin      (imprescindible)
```

Son unos 22 MB, casi todo la tarjeta. Copia la carpeta tal cual: los `.bat`
usan rutas relativas y `cd /d "%~dp0"`, así que funcionan desde cualquier sitio.

`MANUAL.html` se genera a partir de `docs/GUIA-USO.md` con `tools/md2html.py`:
un único fichero con el CSS embebido, que se abre en cualquier navegador sin
conexión y sigue el tema claro u oscuro del sistema. Necesita Python 3 con el
paquete `markdown`; si no está, se copia `MANUAL.md` y se avisa.

`make dist` termina comprobando con `objdump` que el `.exe` no depende de
ninguna DLL que no esté en `dist/`. Si falta alguna, lo dice y falla.

> Las cuatro DLLs son las únicas externas: el resto de dependencias
> (`KERNEL32`, `USER32`, `WINMM`, `WS2_32`, `comdlg32`...) son de Windows. Si se
> añade una biblioteca nueva al emulador, hay que ampliar `DIST_DLLS` en el
> `Makefile`.

`make dist-clean` borra `dist/` (también lo hace `make clean`).

---

## 3. Ejecutar

### Con el lanzador (recomendado)

Hay **dos** lanzadores, según si quieres depuración HTTP o no:

| Script | Depuración HTTP | Cuándo usarlo |
|---|---|---|
| `run.sh` / `run.bat` | **No** | uso normal, jugar |
| `run_debug.sh` / `run_debug.bat` | **Sí** (8080) | depurar, ver pantalla desde el navegador o una IA |

```bash
./run.sh                         # UART 4000, sin depuracion
./run_debug.sh                   # UART 4000, debug en http://localhost:8080

./run.sh 4001                    # otro puerto de UART
./run_debug.sh 4000 otra.img     # otra imagen de SD
./run_debug.sh 4000 tarjeta.img 9000   # debug en el puerto 9000
```

En Windows, `run.bat` y `run_debug.bat` con los mismos argumentos.

El lanzador añade `/ucrt64/bin` al `PATH`, compila si falta el `.exe` o si las
fuentes son más nuevas, y muestra un resumen antes de arrancar.

> ⚠️ **Solo puede haber un emulador por puerto de UART.** Si abres `run.bat`
> con la otra ventana aún abierta, el segundo **no** arranca y lo dice:
>
> ```
> ERROR: no se pudo abrir el UART en el puerto 4000.
> Seguramente ya hay otro emulador en marcha usando ese puerto.
>   - Cierra la otra ventana del emulador, o
>   - usa otro puerto:  run.bat 4001
> ```
>
> Antes esto no se detectaba: en Windows `SO_REUSEADDR` deja que el segundo
> proceso se enganche a un puerto ya escuchando, así que abría su ventana como si
> nada y el UART lo atendía el primero (el segundo parecía "pegado").

### Directo

```bash
./emulador.exe <rom.bin> [puerto] [tarjeta.img] [opciones]
```

| Argumento | Descripción | Por defecto |
|---|---|---|
| `rom.bin` | ROM de 16 KB del monitor (obligatorio) | — |
| `puerto` | Puerto TCP del UART | `4000` |
| `tarjeta.img` | Imagen de SD (se crea formateada si no existe) | ninguna (sin SD) |
| `--debug[=PUERTO]` | Servidor de depuración HTTP | **desactivado** (puerto al activarlo: 8080) |

> **Consejo:** pasar `tarjeta.img` es lo normal. Sin ella el monitor responde
> `Error SD: 03`.

The depurador HTTP está **desactivado por defecto**. Se activa cuando se necesita
ver la pantalla o el estado desde fuera:

```bash
./emulador.exe rom/monitor.bin 4000 tarjeta.img --debug        # puerto 8080
./emulador.exe rom/monitor.bin 4000 tarjeta.img --debug=9000   # otro puerto
EMU_DEBUG_PORT=8080 ./emulador.exe rom/monitor.bin 4000 tarjeta.img
```

También se acepta el nombre antiguo `--debug-http[=PUERTO]`.

---

## 4. Conectar el terminal

El UART se expone como **socket TCP crudo**. Se puede usar PuTTY, Tera Term,
`telnet`/`nc` o un script.

### Configuración de PuTTY / ExtraPuTTY

| Ajuste | Valor |
|---|---|
| Host Name | `localhost` |
| Port | `4000` |
| Connection type | **Raw** |
| Terminal-type string | `xterm` |
| **Local echo** | **Force off** |
| **Local line editing** | **Force off** |

`Connection → Data`, `Terminal → Features`. Las dos últimas son **imprescindibles**:
en `Auto`, el terminal añade sus propios saltos de línea y se ven prompts de más.

### Con el hardware real

Es equivalente: `Serial`, `COM5`, `115200`. El emulador reproduce el mismo flujo
de bytes (verificado carácter a carácter).

---

## 5. Depuración por HTTP

Se activa con **`--debug`** (puerto 8080) o **`--debug=PUERTO`**; sin ese flag el
emulador no abre ningún puerto HTTP. Es la herramienta principal para inspeccionar
lo que genera un programa: está pensada para que **una IA (o un script) vea la
pantalla sin intervención humana**.

```bash
./emulador.exe rom/monitor.bin 4000 tarjeta.img --debug
# Debug HTTP: http://localhost:8080  (pantalla, VRAM, estado, RAM)
```

### Rutas

| Ruta | Tipo | Contenido |
|---|---|---|
| **`POST /run?name=X.BIN&addr=0800`** | texto | **Reinicia, carga y ejecuta** (cuerpo = binario). Equivale al botón `RUN` |
| **`/joy?press=left,fire&hold=200`** | texto | **Pulsa el joystick** (puerto 1) sin pasar por el UART. `release=1` suelta todo |
| **`/btn?press=a,b&hold=200`** | texto | **Pulsa BTN_A/BTN_B** (`$C005`). `release=1` los suelta |
| `/` | HTML | Índice con vista previa del vídeo (se refresca sola) + panel de estado en vivo |
| `/screen.png` | PNG | **Último frame presentado** (320×240): lo que se vio de verdad |
| `/screen.png?scale=2` | PNG | La misma captura ampliada ×2, ×3 o ×4 (útil para leer texto) |
| `/screen.ppm` | PPM | La misma imagen sin comprimir (P6), para herramientas sin decodificador PNG |
| `/console.txt` | texto | Pantalla de la **consola** (80×24), tal como la interpreta el terminal |
| `/console.png` | PNG | Captura de la consola (640×384), con sus colores ANSI y glifos CP437 |
| `/sdcard/ls` | texto | Archivos de la SD y espacio libre |
| `POST /sdcard/write?name=X.BIN` | texto | Añade un archivo (cuerpo = datos binarios) |
| `/sdcard/delete?name=X.BIN` | texto | Borra un archivo |
| `/sdcard/rename?name=X.BIN&to=Y.BIN` | texto | Renombra un archivo |
| `/sdcard/read?name=X.BIN` | binario | Devuelve los bytes del archivo (`X-File-Name`, `X-File-Size`) |
| `/sdcard/remount` | texto | Fuerza el re-montaje del monitor (`sd` por el UART) |
| `/uart?cmd=TEXTO` | texto | Escribe en el UART como PuTTY y añade Enter. También `?data=` o POST |
| `/vram.txt` | texto | Tilemap, atributos y OAM en hexadecimal + vista ASCII 40×30 |
| `/vram.json` | JSON | Lo mismo que `/vram.txt` pero estructurado, para procesarlo con código |
| `/state.txt` | texto | CPU/UART, LEDs, Core de Vídeo y registros del SID |
| `/ram.bin` | binario | Los 32 KB de RAM tal cual |
| `/ram.bin?start=512&len=256` | binario | Un trozo concreto de la RAM |

### Ejemplos

Vista previa en el navegador (la imagen y el estado se actualizan solos):

```
http://localhost:8080/
```

Guardar una captura desde la línea de comandos:

```bash
curl -o pantalla.png http://localhost:8080/screen.png
curl -o pantalla_grande.png "http://localhost:8080/screen.png?scale=2"
```

Capturar la **consola** de un programa de texto (Tetris, editor, menús):

```bash
curl http://localhost:8080/console.txt          # 80x24 en texto plano
curl -o consola.png "http://localhost:8080/console.png?scale=2"
```

> **`/screen.png` no reconstruye la imagen.** Devuelve el último frame que
> `Video::render()` pintó (se guarda en `last_frame()`), así que la captura
> muestra lo que salió por pantalla aunque entre medias la CPU haya cambiado la
> VRAM. Para ver el **estado actual** de la VRAM está `/vram.txt`.
>
> Si el emulador se lanzó sin ventana o aún no ha pintado ningún frame,
> `/screen.png` responde `503`.

`/console.txt` es lo más útil para un agente: permite comprobar qué está
mostrando un programa de terminal sin abrir la ventana ni interpretar imágenes.

Añadir un archivo a la SD **con el emulador en marcha**:

```bash
curl --data-binary @JUEGO.BIN "http://localhost:8080/sdcard/write?name=JUEGO.BIN"
curl "http://localhost:8080/sdcard/ls"
curl "http://localhost:8080/sdcard/delete?name=JUEGO.BIN"
curl "http://localhost:8080/sdcard/rename?name=JUEGO.BIN&to=JUEGO2.BIN"
```

> **El monitor cachea el directorio**: tras inyectar por HTTP, los archivos
> nuevos no aparecen en `LS` hasta que se re-monta la SD. La ventana **sí**
> re-monta sola cuando añades, borras o renombras desde su GUI, y estos
> endpoints también lo hacen solos (o fuerza el re-montaje con
> `/sdcard/remount`). El archivo **sí** está escrito y en `/sdcard/ls` aparece
> siempre.

Escribir en el UART (como si teclees en PuTTY, sin PuTTY):

```bash
curl "http://localhost:8080/uart?cmd=ls"            # envía "ls" + Enter
curl "http://localhost:8080/uart?data=ls%0D"        # lo mismo, con %0D = Enter
curl "http://localhost:8080/uart?cmd=sd%3A"         # %3A = ':'
printf 'help\r' | curl --data-binary @- http://localhost:8080/uart   # bytes crudos
```

Detalles del endpoint `/uart`:

| | |
|---|---|
| Método | **GET** o **POST** (da igual) |
| `?data=TEXTO` | Envía el texto tal cual. Los `%XX` se decodifican y `+` es un espacio |
| `?cmd=TEXTO` | Igual, pero **añade el Enter (`\r`)** al final |
| Cuerpo del POST | Si no hay `data` ni `cmd`, se envían los bytes del cuerpo **tal cual**, sin decodificar |
| `?cmd=` vacío | Devuelve `400` y **no envía nada** (un Enter suelto hacía que el monitor respondiera `ERR:`) |
| Respuesta | Solo confirma cuántos bytes se enviaron; **no** espera al monitor |
| Salida del monitor | Se lee aparte con `/console.txt` (o con PuTTY) |

El endpoint es **asíncrono**: no hay forma de que la propia petición espere al
monitor (no se implementa a propósito, porque no hay una señal fiable de cuándo
termina un comando). El patrón es enviar y luego leer la consola:

```bash
curl -s "http://localhost:8080/uart?cmd=ls" >/dev/null
sleep 0.5                                          # dar tiempo al monitor
curl -s "http://localhost:8080/console.txt" | tail -20
```

`\r` (`%0D`) es el Enter del monitor; `\n` (`%0A`) solo hace saltar de línea
sin ejecutar el comando. Hay un tope de 64 KiB en la FIFO de entrada: si se
llena, los bytes sobrantes se pierden (overrun, igual que en el hardware).

Leer el estado del sistema:

```bash
curl http://localhost:8080/state.txt
curl http://localhost:8080/vram.txt
```

Volcar la RAM (por ejemplo la página cero y la pila):

```bash
curl -o zp.bin "http://localhost:8080/ram.bin?start=0&len=256"
```

### Uso desde un agente de IA

Guía práctica para automatizar con el emulador. **El primer punto es el más
importante**: si se ignora, el emulador parece "caerse".

#### 1. Lanzarlo desacoplado (obligatorio)

Un agente suele ejecutar cada comando en una llamada distinta del shell. Si el
emulador se lanza ahí, **el shell lo mata al terminar esa llamada**: el proceso
desaparece sin ningún error y parece un crash.

La forma más simple es usar el script incluido:

```bash
python tools/emu_agent.py start      # arranca desacoplado y espera a que responda
```

Equivale a esto, si se prefiere a mano:

```bash
# MAL: el emulador muere al acabar esta llamada
(./emulador.exe rom/monitor.bin 4000 tarjeta.img --debug &)

# BIEN: proceso independiente que sobrevive
powershell -Command "Start-Process -FilePath '.\emulador.exe' -ArgumentList \
  'rom/monitor.bin','4000','tarjeta.img','--debug' \
  -RedirectStandardOutput '.tmp\emu.log' -RedirectStandardError '.tmp\emu.err' \
  -WindowStyle Normal"
```

En Linux/macOS sería `setsid ./emulador.exe ... > .tmp/emu.log 2>&1 &`.

Opciones útiles:

| Opción | Para qué |
|---|---|
| `--debug` | Activa el HTTP (sin esto no hay capturas) |
| `EMU_AUDIO_DEVICE="..."` | Evita el dispositivo virtual (latencia) |
| `EMU_TRACE=1` | Informa de anomalías de rendimiento |
| `EMU_WAV=ruta.wav` | Graba el SID, para análisis de audio |

#### Herramienta `tools/emu_agent.py`

Envuelve el flujo completo, para no repetir estos detalles en cada sesión:

```bash
python tools/emu_agent.py start                      # arranca y espera
python tools/emu_agent.py load PACMAN.BIN 0800       # carga por el UART
python tools/emu_agent.py run 0800                   # ejecuta
python tools/emu_agent.py screenshot pantalla.png    # captura PNG
python tools/emu_agent.py state                      # /state.txt
python tools/emu_agent.py vram                       # /vram.json
python tools/emu_agent.py ram 0 256                  # RAM en hex
python tools/emu_agent.py status                     # ¿sigue vivo?
python tools/emu_agent.py stop                       # detener
```

`start` sondea hasta que el emulador responde (no duerme un tiempo fijo) y
`status` comprueba si el proceso vive y si el HTTP contesta: las dos cosas que
un agente debe mirar antes de concluir que algo falla.

#### 2. Esperar a que esté listo

No dormir un tiempo fijo: **sondear** hasta que responda.

```python
import time, urllib.request

for _ in range(50):
    try:
        urllib.request.urlopen("http://127.0.0.1:8080/", timeout=1)
        break
    except OSError:
        time.sleep(0.2)
else:
    raise RuntimeError("el emulador no arrancó")
```

#### 3. Conectar al UART y cargar el programa

El UART es un socket TCP crudo en el puerto 4000 (o el que se indique).

```python
import socket, time

s = socket.create_connection(("127.0.0.1", 4000), timeout=5)
time.sleep(0.5)          # da tiempo al monitor a mandar el prompt
s.sendall(b"load JUEGO.BIN 0800\r")
time.sleep(2.5)          # el monitor carga y responde
s.sendall(b"r 0800\r")   # ejecutar
time.sleep(2)
```

> **La dirección importa:** debe coincidir con la de enlace del binario. El SID
> player va en `2700`, no en `0800`. Cargarlo mal no da error: ejecuta basura y
> no imprime nada.

#### 4. Observar el resultado

```python
import urllib.request

png = urllib.request.urlopen("http://127.0.0.1:8080/screen.png").read()
open("pantalla.png", "wb").write(png)   # analizar con PIL
```

| Qué se quiere saber | Dónde |
|---|---|
| Cómo se ve | `/screen.png` (o `?scale=2` para leer texto) |
| Qué debería dibujarse | `/vram.json` (tilemap, atributos, sprites) |
| Si el programa toca el vídeo | `/state.txt` → `tiles escritos` |
| Estado del joystick y LEDs | `/state.txt` → `puerto 1` y `puerto 2` |
| Registros del SID | `/state.txt` → `voz N` y `envolventes` |
| Qué hay en RAM | `/ram.bin?start=0&len=256` |

#### 5. Comprobar que sigue vivo antes de concluir

Si una petición falla, **no asumir un bug**: comprobar el proceso.

```python
import subprocess
alive = "emulador.exe" in subprocess.run(
    ["tasklist", "/FI", "IMAGENAME eq emulador.exe"],
    capture_output=True, text=True).stdout
```

Si no está vivo y se lanzó con `&`, es el cierre del shell. Relanzarlo
desacoplado y repetir.

#### 6. Pararlo al terminar

```bash
taskkill //F //IM emulador.exe
```

#### Errores típicos de un agente

| Error | Consecuencia |
|---|---|
| Lanzarlo con `&` en una llamada del shell | Parece que se cae |
| Usar `sleep` fijo en lugar de sondear | Peticiones que fallan al arrancar |
| Usar `localhost` la primera vez | Espera de hasta 1,6 s (resolución DNS) |
| Olvidar `--debug` | `ConnectionRefused` en el puerto 8080 |
| Cargar en la dirección equivocada | Pantalla en blanco, sin mensaje de error |
| Concluir "va congelado" de una captura | Dos capturas nunca son idénticas (y no deben serlo) |
| Poner espacios sin codificar en `?cmd=` | `curl` falla con `exit 3` y no se envía nada |
| Recompilar sin mirar antes | Trabajo duplicado y se pisa el `.exe` del usuario |

`curl` no acepta espacios en la query. Hay que codificarlos como `%20`:

```bash
# MAL: curl sale con codigo 3 y no manda nada
curl "http://localhost:8080/uart?cmd=LOAD LAUNCHER 0800"

# BIEN
curl "http://localhost:8080/uart?cmd=LOAD%20LAUNCHER%200800"
```

#### Encadenar el ciclo en una sola llamada

Reiniciar, cargar, ejecutar y capturar no son cuatro decisiones: son **un
paso**. Separarlos en llamadas sueltas multiplica el tiempo de espera por el
número de idas y vueltas.

```bash
python tools/emu_agent.py stop  >/dev/null 2>&1; sleep 1
python tools/emu_agent.py start >/dev/null 2>&1; sleep 4
curl -s "http://localhost:8080/uart?cmd=LOAD%20PACMAN.BIN%200800" >/dev/null; sleep 2
curl -s "http://localhost:8080/uart?cmd=R%200800" >/dev/null; sleep 3
curl -s -o captura.png http://localhost:8080/screen.png
curl -s http://localhost:8080/console.txt | grep "bytes en"
```

Los tiempos **no son opcionales**: `start` tarda ~4 s en escuchar, un `LOAD`
grande ~2 s y el primer redibujado del programa ~3 s. Si se acortan, la captura
sale antes de que el programa pinte y parece que no funciona.

#### Comprobar qué se cargó de verdad

Cuando "sigue viéndose igual", el tamaño que reporta el monitor no falla nunca:

```bash
curl -s http://localhost:8080/console.txt | grep "bytes en"
# OK: 13960 bytes en $0800-$3E87
```

Si ese número no coincide con el `.bin` que se cree haber copiado, el problema
está en la tarjeta o en el nombre del fichero, **no en el código**. Para mirar
la tarjeta sin herramientas externas:

```bash
curl -s http://localhost:8080/sdcard/ls
curl -s -o copia.bin "http://localhost:8080/sdcard/read?name=PACMAN.BIN"
```

> A diferencia de lo que se podría suponer, **no hace falta reiniciar** para
> cambiar de imagen: el módulo SD del panel tiene el botón *Montar* (acción
> `mount_img`) y `SdCardImpl` trabaja sobre el fichero en disco.

> **Nota:** el PNG va sin comprimir (deflate "stored") porque no se depende de
> zlib. Pesa ~230 KB, pero se genera en memoria y se envía por tramos, así que
> **no detiene la emulación** mientras tanto.

### Qué contiene `/vram.txt`

```
=== TILEMAP (64 x 32, area 00) ===            mapa completo en hexadecimal
=== ATRIBUTOS (64 x 32, area 01) ===          atributos de cada celda
=== OAM (48 sprites: X, Y, tile, flags) ===   solo los sprites activos, con paleta y flags
=== TILEMAP COMO TEXTO (40x30) ===            zona visible como caracteres
```

### Qué contiene `/vram.json`

```json
{
  "ancho": 64,
  "alto": 32,
  "tilemap":   [[0, 0, 32, ...], ...],
  "atributos": [[0, 1, ...], ...],
  "texto":     ["..................................", ...],
  "sprites":   [{"n": 0, "x": 80, "y": 120, "tile": 3, "flags": 1}, ...]
}
```

### Qué contiene `/state.txt`

```
GPIO:
  LEDs   : 3F  [######]  (bit5 = LEFT ... bit0 = RIGHT, 1 = encendido)
  dir1/dir2: 00 / C0 (1 = entrada)
VIDEO ($D800-$D818):
  tiles escritos: 812 de 2048 celdas
  sprites activos: 12 de 32
  texto visible (24x40 desde fila 0):
    |HOLA MUNDO                              |
    ...
SID ($D400-$D41F):
  voz 1: freq=  1234 ($04D2) pw=  512 ctrl=41 SAW ad=0F1A sr=48
  ...
  filtro: fc=1024 rutas=0F modo=10 volumen=15/15
UART ($C020-$C023):
  STATUS=01 TX_READY
  baud_div=58
```

`tiles escritos` es un indicador rápido de si el programa ha llegado a tocar el
vídeo. Si dice `0 de 2048` y la pantalla es de un color plano, el Core de Vídeo
no ha recibido nada (síntoma típico de un programa que aún no ha arrancado o que
se ha colgado antes de inicializar el vídeo).

### Activar, cambiar de puerto o desactivar

| Forma | Ejemplo |
|---|---|
| Activar (8080) | `./run.sh 4000 tarjeta.img --debug` |
| Otro puerto | `./emulador.exe rom/monitor.bin 4000 tarjeta.img --debug=8081` |
| Variable de entorno | `EMU_DEBUG_PORT=8081 ./run.sh` |
| Desactivado (por defecto) | no pasar nada |
| Desactivarlo | no pasar el flag (es el valor por defecto) |

El servidor escucha solo en `127.0.0.1`: no queda expuesto a la red.

---

## 6. Variables de entorno

| Variable | Efecto | Ejemplo |
|---|---|---|
| `EMU_DEBUG_PORT` | Puerto del servidor de depuración (`0` = desactivar) | `EMU_DEBUG_PORT=9000` |
| `EMU_AUDIO_DEVICE` | Fuerza un dispositivo de audio por nombre | `EMU_AUDIO_DEVICE="Altavoces (Realtek(R) Audio)"` |
| `EMU_WAV` | Vuelca la salida del SID a un WAV | `EMU_WAV=grabacion.wav` |
| `EMU_TRACE` | Muestra avisos de rendimiento y audio | `EMU_TRACE=1` |
| `EMU_FULLSCREEN` | Arranca en vista de pantalla completa (solo vídeo) | `EMU_FULLSCREEN=1` |
| `SDL_AUDIODRIVER` | Fuerza el backend de audio de SDL | `SDL_AUDIODRIVER=directsound` |

### Si el sonido va por detrás del vídeo

Casi siempre es el **dispositivo de audio**, no el emulador. Al arrancar, la
lista de dispositivos marca los que reenvían el audio:

```
audio: 4 dispositivos de salida
audio:   [0] Altavoces (Steam Streaming Speakers)  <- virtual: añade retraso
audio:   [1] Altavoces (Realtek(R) Audio)
audio:   [3] Altavoces (EDIFIER  R19U)
```

Los **virtuales** (Steam Streaming, Nahimic, VB-Audio) codifican o procesan la
señal antes de reproducirla y añaden decenas o cientos de milisegundos. El
emulador no puede compensarlo porque el retraso está fuera de él.

Solución: fijar el dispositivo físico.

```bash
EMU_AUDIO_DEVICE="Altavoces (Realtek(R) Audio)" ./run.sh
```

Lo que sí controla el emulador son unos **~42 ms** (colchón del búfer + período
del callback). Ese valor se ve con `EMU_TRACE=1`.

Ejemplo combinado:

```bash
EMU_WAV=cancion.wav EMU_AUDIO_DEVICE="Altavoces (EDIFIER  R19U)" ./run.sh
```

---

## 7. Herramientas de SD

`tools/sd_tool.py` manipula la imagen sin arrancar el emulador.

```bash
python tools/sd_tool.py list    tarjeta.img                     # listar
python tools/sd_tool.py inject  tarjeta.img juego.bin JUEGO.BIN # añadir
python tools/sd_tool.py extract tarjeta.img JUEGO.BIN salida.bin
python tools/sd_tool.py delete  tarjeta.img JUEGO.BIN
python tools/sd_tool.py format  tarjeta.img [MB]                # FAT16 (16 MB; minimo 4)
python tools/sd_tool.py info    tarjeta.img
python tools/sd_tool.py convert tarjeta.img                     # MicroFS -> FAT
```

**Formato (monitor v3.0.0 y posteriores):** la tarjeta es **FAT16 o FAT32**, como en un PC: un
MBR con la partición en el sector 2048 (o la FAT sola, sin MBR). El emulador crea
las imágenes nuevas en FAT16, y el monitor ofrece formatear una que no tenga FAT.
Una imagen nueva mide **como mínimo 4 MB** (el emulador y `sd_tool.py format`
suben a 4 un tamaño menor): la partición empieza en el primer MB y una FAT16
necesita al menos 4085 clusters, porque el monitor no acepta FAT12.

**Imágenes MicroFS** (monitor v2.9.x y anteriores): el monitor v3.0.0 y los
posteriores no las leen. `convert` las pasa a FAT con todos sus archivos y guarda
la original como `tarjeta.img.microfs`. Al abrir una, el emulador avisa.

**Carpetas (monitor v3.1.0 y posteriores):** en el terminal del monitor, `CD`, `MKDIR` y
`RMDIR` manejan carpetas (`CD /JUEGOS`, `CD ..`), y `LOAD`, `SAVE`, `DEL` y `LS`
trabajan en la carpeta actual, que sale en el prompt (`/JUEGOS>`). En cambio, la
ventana del emulador (`+ Añadir`, borrar, renombrar), el servidor de
depuración (`/sdcard/...`, `/run`) y `sd_tool.py` solo manejan los **archivos
del raíz**: no muestran las carpetas ni lo que hay dentro, y no dejan crear un
archivo con el nombre de una carpeta. Para meter archivos en una carpeta, se
añaden al raíz y se copian con el monitor (`LOAD` en el raíz, `CD` y `SAVE`), o
se prepara la tarjeta en el PC.

**Nombres:** 8.3, con archivos de hasta **65535
bytes**. `LS` del monitor (v3.2.0) los muestra todos; hasta la v3.1.0 solo los
**16 primeros**, aunque los demás se cargaban con `LOAD` igual. Un nombre 8+3 completo se lista sin punto para que quepa en los 11
caracteres de la ROM API: `ABCDEFGH.BIN` sale como `ABCDEFGHBIN`, y los dos
nombres valen para `LOAD`.

> **Los nombres largos se recortan, no se rechazan.** Al añadir un archivo desde
> la ventana (`+ Añadir`) o con `sd_tool.py`, un nombre de Windows como
> `river_raid_deluxe.bin` entra como `RIVER_RA.BIN`. Lo que sí se rechaza es un
> nombre vacío o con caracteres que no caben en 8.3 (`/`, `\`, `:`, `*`).

**Otras herramientas:**

| Script | Uso |
|---|---|
| `tools/gen_font.py` | Regenera `src/video/font_c64.h` desde `font_data.vhd` |
| `tools/extract_rom.py` | Extrae la ROM de 16 KB de un `rom.vhd` |
| `tools/diag_rx.cpp` | Diagnóstico del bucle de entrada del monitor (sin red) |

---

## 8. Mapa de memoria

| Rango | Uso |
|---|---|
| `$0000-$7FFF` | RAM 32 KB (en la placa, 2 KB de BSRAM y 30 KB de PSRAM, sin wait-states). El reset no la borra |
| `$8000-$BFFF` | ROM del monitor 16 KB |
| `$FFFA-$FFFF` | Vectores NMI/RESET/IRQ (mapeados dentro de la ROM) |
| `$C000-$C005` | GPIO: puerto 1 (joystick), puerto 2 (6 LEDs), configs, flag de usuario y pulsadores |
| `$C020-$C023` | UART: datos TX/RX, STATUS/CONTROL, baudrate |
| `$C030-$C03F` | Timer / RTC: contadores con latch, timer programable |
| `$C040-$C047` | SPI: datos, estado, CS para la SD |
| `$C050-$C05F` | Multiplicador/divisor: operandos, producto, cociente, resto, control |
| `$D400-$D41F` | SID 6581 |
| `$D800-$D827` | Core de Vídeo: puerto indirecto VRAM, scroll, paletas, IRQ, colisión, fundido |
| `$D900-$D9EF` | OAM sombra del vídeo (48 sprites) |

Detalle completo en `../fpga-6502-16k/docs/07-MANUAL-PROGRAMACION.md`.

### Cómo reparte la RAM el monitor (v3.3.0)

| Rango | Uso |
|---|---|
| `$0002-$0027` | Página cero del monitor (`$0E-$0F` = puntero de su pila de cc65) |
| `$0020-$007F` | Página cero de los programas |
| `$00F0-$00F7` | Parámetros de la ROM API |
| `$0100-$01FF` | Pila del 6502 (compartida) |
| `$0200-$076F` | Variables del monitor y del FAT (tabla de archivos en `$0254`) |
| `$0770-$077D` | Variables de vídeo de la ROM (monitor v3.9.0: `$0770` frames, `$0771` fade_level) |
| `$077E-$077F` | Vector de IRQ en RAM (monitor v3.6.0): la IRQ hace `JMP ($077E)` |
| `$0780-$07FF` | Pila de cc65 del monitor (crece hacia abajo desde `$07FF`) |
| `$0800-$7FFF` | **RAM para programas** (30 KB seguidos) |
| `$BDC0-$BE3F` | Segunda tabla de vídeo de la ROM API (`V2`, monitor v3.9.0) |
| `$BE40-$BEFF` | Tabla de vídeo de la ROM API |
| `$BF00-$BF9C` | Tabla de la ROM API, firma `ROMAPI` y funciones de carpetas |

- Hasta la v2.8.0 la pila del monitor estaba en `$3E00-$3FFF`, en medio de la
  RAM. Los programas compilados para esa versión que guardan datos en
  `$0660-$07FF` deben recompilarse (`vi_4mon`, `assembler_4mon` y `Chess_4mon`
  ya lo están).
- Los programas no deben escribir en `$0200-$07FF`: la ROM API usa esas
  variables y esa pila mientras el programa corre.
- Para ver la pila del monitor:
  `curl -o pila.bin "http://localhost:8080/ram.bin?start=1920&len=128"`
  (`$0780`, 128 bytes; hasta la v2.9.2 era `$0660-$07FF`).

### Registros que más se usan al depurar

**UART (`$C020-$C023`)**

| Dir | Lectura | Escritura |
|---|---|---|
| `$C020` | RX: dato recibido (limpia RX_VALID) | TX: envía un byte |
| `$C021` | STATUS: overrun(4) error(3) busy(2) rx_valid(1) tx_ready(0) | CONTROL: IRQ TX(0) RX(1), reset flags(7) |
| `$C022/$C023` | BAUD bajo/alto | idem |

**SID (`$D400-$D41F`)**

| Dir | Uso |
|---|---|
| `$D400+7·v` | freq (16 bits) de la voz v |
| `$D402+7·v` | ancho de pulso (12 bits) |
| `$D404+7·v` | control: ruido(7) pulso(6) sierra(5) triángulo(4) test(3) anillo(2) sync(1) gate(0) |
| `$D405+7·v` | attack/decay |
| `$D406+7·v` | sustain/release |
| `$D415-$D418` | filtro (corte, rutas, resonancia/modo, volumen) |
| `$D41C` | ENV3 (compatible C64) |
| `$D41D/$D41E` | **ENV1/ENV2** — extensión VU meter de este hardware |
| `$D41F` | **ENV_MAX** — máximo de las tres |

El SID player usa `$D41D-$D41F` para mover los 6 LEDs.

**Vídeo (`$D800-$D82F`, `$D900-$D9EF`)**

| Dir | Uso |
|---|---|
| `$D800` | dirección baja de VRAM |
| `$D801` | `area<<6 \| dir[10:8]` (+ bit 5 = plano 1 en patrones, + bit 4 = banco de tiles en el área de fondo) |
| `$D802` | dato; **escribirlo dispara** la escritura; leerlo da el dato de la dirección actual (Fase 27) |
| `$D803` | STATUS (R): bit7 VBLANK, bit6 OVERFLOW, bit5 SOLID_HIT, bit4 VIDEO_READY, bit3 SPR_HIT |
| `$D804-$D807` | scroll X/Y (bajo y alto) |
| `$D813-$D815` | paleta: índice, byte bajo, byte alto (dispara) |
| `$D816` | SETUP: relanza las fases de init y **re-expande la fuente** |
| `$D817` | SETUP_ST (R): bit4 VIDEO_READY, bit0 BUSY |
| `$D818` | color del trazo de la fuente (2 bits): 0 invisible, 1, 2, 3 = blanco |
| `$D819`-`$D81C` | tabla de scroll por línea: control (bit0 X, bit1 Y), línea, valor bajo, valor alto + tabla (bit 7) → escribe y avanza |
| `$D81D` | copia la OAM sombra a la OAM al empezar el próximo VBLANK (cualquier valor) |
| `$D81E` | IRQ_CTRL (W): bit0 IRQ de VBLANK, bit1 IRQ de línea |
| `$D81F` | IRQ_LINE (W): línea lógica de la IRQ de línea (240-255 = nunca) |
| `$D820` | IRQ_STAT (R): pendientes, bit0 VBLANK, bit1 línea; (W) 1 = borra el bit |
| `$D821`-`$D824` | SPR_COLL (R): sprites 0-31 que tocaron a otro en el frame anterior (bit n = sprite n) |
| `$D825` | FADE (W): fundido, bits 3:0 nivel (0 normal, 15 negro/blanco), bit 4 a blanco |
| `$D826`-`$D827` | SPR_COLL (R) de los sprites 32-39 y 40-47 |
| `$D828` | LS_COUNT (W): líneas de la tabla por línea que escribe cada `LS_HI` (1 tras el reset; 0 = 256) |
| `$D82E` | VID_STEP (W): paso del auto-incremento de `$D82F` (1 tras el reset) |
| `$D82F` | VID_DATA_INC (R/W): como `$D802` y después avanza la dirección (patrones: plano 0/1 alternados) |
| `$D900`-`$D9EF` | OAM sombra: 240 bytes de lectura y escritura, formato de la OAM. La copia lleva 160 hasta que el programa escribe en `$D9A0`-`$D9EF`; el reset y el SETUP ocultan los sprites 32-47 |

Áreas de VRAM: `$00` tilemap, `$40` atributos, `$80` patrón fondo plano 0,
`$A0` patrón fondo plano 1 (`$90`/`$B0`: los mismos, en el banco 1), `$C0` OAM,
`$C8` patrón sprite plano 0, `$E8` patrón sprite plano 1.

**Tiles de fondo: 512**, en dos bancos de 256 (core de fpga-6502-16k con 512 tiles).
El tilemap guarda los 8 bits bajos del tile y el **bit 3 del atributo** (`BANK1`)
dice si es del banco 1 (tiles 256-511). Al escribir patrones, el bit 4 de `$D801`
elige el banco: `$80`/`$A0` banco 0, `$90`/`$B0` banco 1. La fuente está en el
banco 0 y el setup (`$D816`) no toca el banco 1.

**Patrones de sprite: 256** (índices 0-255; antes 128 y, antes aún, 64). La
dirección es `patron*8 + fila` (0-2047): los bits 10-8 van en los bits 2-0 de
`$D801` (`$C8`-`$CF` plano 0, `$E8`-`$EF` plano 1). El campo `TILE` del OAM usa
los 8 bits.

**Core de 8+8 paletas** (fpga-6502-16k `c1a4b00`, monitor v3.3.0):

- **8 paletas de fondo y 8 de sprite.** `PAL_PTR` (`$D813`) es de 6 bits:
  entradas 0-15 fondo 0-3, 16-31 sprite 0-3, 32-47 fondo 4-7 y 48-63 sprite 4-7.
  El auto-incremento satura en 63. Las paletas 4-7 arrancan como copia de las
  0-3. `BG_COLOR` sigue siendo la entrada 15 (la 47 no lo es).
- **Paleta de sprite** en FLAGS: bits 1-0 y **bit 3** (el bit 2 es el bit 8 de X).
- **Atributo de celda:** bits 2-0 paleta (0-7), bit 3 **BANK1** (tiles 256-511),
  bit 4 SÓLIDO, bit 5 **FLIP_X**,
  bit 6 **FLIP_Y** y bit 7 **PRIO**: los píxeles opacos de la celda tapan a
  cualquier sprite (por los transparentes se sigue viendo). Los flips no cambian
  la colisión, que es por celda.

Para verlo: el ejemplo `examples/novedades` de `videocore-6502-cc65` se ve igual
en el emulador que en la placa. Los 512 tiles y los 256 patrones de sprite se
prueban con `examples/bancos`.

**Tabla de scroll por línea, OAM sombra y 16 sprites por línea** (fpga-6502-16k,
monitor v3.5.0):

- **Tabla por línea** (`$D819`-`$D81C`): con la tabla de un eje activa, la línea
  lógica L usa `tabla[L]` como scroll de ese eje en vez del de su banda. El reset de la
  placa apaga `LS_CTRL`; la tabla se conserva. El barrido de colisión usa la línea 239.
- **OAM sombra** (`$D900`-`$D9EF` y `$D81D`): la sombra se lee y se escribe como memoria
  y `$D81D` deja pedida la copia, que `Video::tick_frame` hace entera al llegar a
  la línea 480 (principio del VBLANK) si el init/setup ha terminado, igual que el core.
  Lo escrito después por el puerto `$D800`-`$D802` vale hasta la siguiente copia. El
  reset de la placa cancela la copia pendiente; la sombra se conserva.
- **16 sprites por línea** (`NSL = 16`).

Se prueban con `examples/raster`.

**IRQ de vídeo, colisión sprite↔sprite y multiplicador/divisor** (fpga-6502-16k Fase 23,
monitor v3.6.0):

- **IRQ** (`$D81E`-`$D820`): `Video::tick_frame` marca el pendiente de VBLANK al llegar a
  la línea 480 y el de línea al empezar la línea física par `2·IRQ_LINE` (< 480). La IRQ
  es por nivel (`pendiente & IRQ_CTRL`) y se suma a las del timer y la UART en el bus.
  Escribir `$D820` borra los bits a 1. El reset de la placa deja `IRQ_CTRL = 0`,
  `IRQ_LINE = $FF` y nada pendiente.
- **Colisión sprite↔sprite** (`$D821`-`$D824` y `$D826`-`$D827`, STATUS bit 3): en la línea 480, antes de
  la copia de la OAM sombra, `barrido_spr_spr` recorre el frame con la OAM vigente y
  marca, en cada píxel, los dos sprites opacos de menor índice entre los 16 aceptados de
  la línea. Igual que el core cuando la OAM no cambia durante el frame visible.
- **Multiplicador/divisor** (`$C050`-`$C05F`, `src/math_unit.cpp`): calcula el resultado
  al leer, con la misma semántica que `math_unit.vhd` (con signo como en C, dividir por
  0 da `$FFFF` y resto = A). `BUSY` se lee siempre a 0.
- La ROM es el monitor v3.6.0: la IRQ salta por el vector en RAM `$077E`.

Se prueban con `examples/irqmath` de `videocore-6502-cc65` (mismo resultado que en la
placa) y con `test_perif`.

**Fundido** (fpga-6502-16k Fase 24, monitor v3.6.1): `$D825` guarda el nivel y
`Video::tick_frame` lo aplica al llegar a la línea 480, como la tabla del core.
`rgb444_to_rgba` pasa cada componente por la misma fórmula: `round(c·k/15)` con
`k = 15 - nivel`, o `15 - round((15-c)·k/15)` a blanco. El reset de la placa pone el
registro a 0; el nivel aplicado cambia en el VBLANK siguiente. Se prueba con
`examples/fade` y con `test_perif`.

**GPIO (`$C000-$C005`)**

| Dir | Uso |
|---|---|
| `$C000` | puerto 1: joystick (bits 3-7, activo en bajo) |
| `$C001` | puerto 2: 6 LEDs (bits 0-5, activo en bajo) |
| `$C002` | configuración puerto 1 (1 = entrada) |
| `$C003` | configuración puerto 2 (el monitor pone `0xC0`) |
| `$C004` | **flag de usuario persistente** (bit 0, R/W) |
| `$C005` | **pulsadores** (R): bit 0 = BTN_A, bit 1 = BTN_B, **0 = pulsado**; resto 0 |

**Pulsadores (`$C005`)**

| | BTN_A | BTN_B |
|---|---|---|
| Teclado (en los dos modos) | **F1** | **F2** |
| Mando | Back / Select | Start |
| Ratón | botón **BTN A** del panel | botón **BTN B** del panel |
| HTTP | `/btn?press=a&hold=200` | `/btn?press=b&hold=200` |

En el panel, junto a los LEDs: el clic izquierdo pulsa mientras se mantiene y el
**derecho lo deja fijado** (otro clic lo suelta), para poder pulsar los dos a la vez.
Se iluminan con lo que lee la CPU.

`/btn?press=a,b` pulsa los dos y `/btn?release=1` los suelta. Su estado sale en
`/state.txt`. El emulador no simula rebotes; en la placa el programa debe filtrarlos.

**Flag de usuario (`$C004`, bit 0)**

Un único bit de lectura/escritura que **sobrevive al reset del sistema**:

- Escribir guarda **solo el bit 0**; los bits 1-7 se ignoran.
- Leer devuelve el bit 0 en la posición 0 y **0 en el resto**.
- No se borra con el reset por botón (`S1`) ni con `Q` del monitor: en el FPGA
  es un flip-flop que no está en el dominio del reset.
- **Solo se pierde al recargar el bitstream** (reiniciar el FPGA). En el
  emulador, solo se pierde al cerrar el emulador.

Pensado para software que necesita recordar un bit entre reinicios (por
ejemplo, "arrancar en modo seguro" tras un fallo).

```
> w C004 01      ; poner el flag
> rd C004
$C004 = $01
> w C004 FF      ; los bits altos no cuentan
> rd C004
$C004 = $01
```

Se emula en `Gpio` (`src/gpio_uart.cpp`) y aparece en `/state.txt` como
`$C004 flag usuario: 0/1`.

**Timer (`$C030-$C03F`)**

| Dir | Uso |
|---|---|
| `$C030-$C033` | ticks 32 bits (**solo por latch**) |
| `$C038-$C03B` | microsegundos 32 bits (**solo por latch**) |
| `$C03C` | latch: bit0 ticks, bit1 µs, bit6 reset µs, bit7 reset ticks |

---

## 9. Cómo emula cada periférico

### CPU

Réplica de `cpu65xx_fast.vhd` (6510 NMOS): los 256 opcodes, modo decimal, rama tomada
y cruce de página. Los opcodes JAM paran la CPU hasta el reset. El bucle principal
ejecuta **3.375 MHz reales** comparando con el reloj de pared, en bloques de 1 ms, y
duerme el resto. Los periféricos avanzan **con cada instrucción**.

`make cosim` la compara con el VHDL usando GHDL: datos y ciclos de programas aleatorios
con todos los opcodes menos JAM.

### UART

Fiel a `uart.vhd`: los bytes del host entran en una FIFO y se publican al CPU
**uno cada ~87 µs** (8N1 a 115200). Importante porque el monitor sondea cuántos
bytes quedan pendientes antes de leer el actual; si se entregan todos de golpe,
el monitor corta el eco.

La transmisión también tarda **~87 µs por byte**: mientras tanto `TX_READY` = 0 y
`TX_BUSY` = 1. Las IRQ de TX y RX llegan a la CPU. La entrada del host espera a que la
CPU lea (tope de 64 KB), así que no se pierde como en un cable real.

### SD / SPI

El SPI replica `spi_master.vhd`: ~11 ciclos de CPU por byte, cola de 1 byte, `RRDY` se
borra al leer `$C040` y los errores `ROE`/`TOE` se quedan hasta el reset. No genera IRQ.

Protocolo SD completo: CMD0/8/55/41/58/17/24, formato **FAT16/FAT32** y persistencia
sector a sector. El fichero de imagen se mantiene **abierto entre escrituras**
(abrirlo y cerrarlo en cada sector bloqueaba el hilo y cortaba el audio).

### Timer

Fiel a `timer_rtc.vhd`. El reloj de sistema es 6.75 MHz y el de CPU 3.375 MHz,
así que **1 µs = 3.5 ciclos de CPU**. Los contadores de ticks y µs corren
siempre; se leen **por latch** (`$C03C`).

La cuenta atrás (`$C034-$C037`) corre a **6,75 MHz / (prescaler + 1)**, con recarga
(bit 2) e IRQ a la CPU (bit 1). `IRQ_FLAG` (bit 3) y `ZERO` (bit 7) se borran
escribiendo 1.

Un error típico: leer el contador vivo en vez del latch hace que el SID player
dé tirones cada pocos frames.

### SID

Wrapper sobre **reSIDfp** (el núcleo de VICE, incluido en `third_party/residfp`).
El reloj es **964285 Hz** (27 MHz / 28, derivado en `Board.vhd`), no el del C64.
Se usa remuestreo `RESAMPLE` a 48 kHz.

Las envolventes se leen en `$D41C` (voz 3, compatible C64) y `$D41D-$D41F`
(extensión VU meter del hardware).

#### Sincronía con el vídeo

El SID avanza con los ciclos de la CPU y se pone al día en cada acceso a sus registros.
La diferencia con el reloj de la tarjeta de sonido se corrige quitando o repitiendo
muestras sueltas (`AudioOutput::push_sincronizado`).

**Latencia del búfer.** El anillo mantiene un colchón (`AUDIO_TARGET_MS`,
por defecto 25 ms) más el período del dispositivo (~21 ms con 1024 muestras):
**~42 ms entre que el juego toca el SID y suena**. No se puede bajar mucho más
sin que un tropiezo del hilo produzca silencios.

Con `EMU_TRACE=1` el emulador informa de la latencia real:

```
EMU: 3.37 MHz | audio: colchon=21.1 ms + periodo=21.3 ms -> latencia ~42.4 ms | underrun=100 ...
```

`underrun` debe quedarse quieto; si sube, el audio se está quedando sin datos.

### Vídeo

Reproduce el Core de Vídeo: tilemap 64×32, atributos, patrones 2bpp planar,
48 sprites con flip y escala 2×, 3 bandas de scroll y 64 entradas de paleta
(8+8 paletas), con flips y prioridad de celda
RGB444. La fuente C64 se carga al arrancar, como hace el FPGA en el setup.

Los sprites siguen el **line buffer de 12 entradas** del core: manda el de
**índice menor**, y el 13.º que cruza una línea **no se dibuja** (ver «Sprites:
gana el índice menor» más abajo).

`tick_frame()` debe llamarse periódicamente: genera VBLANK en `$D803`. Si no se
llama, los juegos que esperan `vc_wait_vblank()` se quedan en bucle.

#### Ritmo de barrido (importante para la velocidad del juego)

El vídeo del FPGA es **858 × 525 píxeles a 27 MHz = 59,94 Hz** (un frame cada
**16,683 ms**). El VBLANK no llena el frame entero: es `v_cnt >= 480`, es decir
**45 líneas de 525 = 8,57 % del frame ≈ 1,43 ms**.

El emulador reproduce esto con un contador de líneas atado al **reloj de pared**:

```
línea actual = us_desde_arranque × 27000 / 858 / 1000
frame         = línea % 525
VBLANK        = frame >= 480
```

Esto importa porque `vc_wait_vblank()` cuenta frames: si el emulador genera el
VBLANK más a menudo que el hardware **el juego entero va acelerado**. No ates el
VBLANK al número de vueltas del bucle principal (da más o menos vueltas según lo
cargado que esté) sino al reloj, como se hace aquí.

Verificado: intervalo medido entre inicios de VBLANK = **16,683 ms (59,94 Hz)**.

> El **timer** (`$C030-$C03F`) es independiente y se avanza con los ciclos de
> CPU reales. Los programas que miden el tiempo con él (como el SID player, que
> usa `$C038-$C03C` a 18320 µs por frame) no se ven afectados por el ritmo del
> vídeo.

#### El render lee la VRAM viva

`render()` pinta directamente desde el tilemap, los atributos, los patrones y el
OAM **del momento**, igual que el `video_core.vhd`, que direcciona la celda de
cada píxel mientras recorre el barrido. No hay instantánea ni copia previa.

Esto es deliberado. Una versión anterior copiaba toda la VRAM al entrar en
`render()` para evitar frames rasgados, y rompía las **escrituras dobles** del
6502: en un RMW (`INC`, `ASL`, `STA` tras read-modify-write...) el chip escribe
primero el valor viejo y luego el nuevo. Con la copia en medio, el valor viejo
ganaba el frame entero y el efecto se veía al revés.

El caso que lo destapó: en Pac-Man las *power pellets* parpadean escribiendo
`TILE_POWER` (`$03`) y `TILE_BLANK` (`$00`). Como el juego carga el patrón del
power pellet también en el tile `$00`, la escritura vieja dejaba ese patrón
pintándose con el atributo de la pastilla: un **cuadrado marrón** que no
desaparecía nunca.

En el hardware no hay carrera porque el software escribe en VRAM dentro del
VBLANK (`vc_wait_vblank()` / `vc_wait_vblank_end()`).

El frame resultante se guarda en `Video::last_frame()` y es lo que sirve
`/screen.png`: así la captura muestra **lo que salió por pantalla**, aunque la
CPU haya tocado la VRAM entre medias. Para el estado actual de la memoria está
`/vram.txt`.

#### Escribir durante el barrido: qué es fiel y qué no

El hardware tiene la VRAM en **doble puerto**: el CPU escribe por uno y el
barrido lee por otro. Escrituras y lecturas son independientes y **la memoria
nunca se corrompe**. El único efecto de escribir a mitad de frame es el
**tearing**: la parte de pantalla ya dibujada muestra el valor viejo y la que
falta por dibujar el nuevo, con un corte horizontal.

El caso que confunde: **el OAM no es «más seguro» que el tilemap**. También se
evalúa línea a línea mientras se llena el line buffer, así que un sprite escrito
a mitad de frame sale partido. El motivo para escribir en VBLANK es la
**coherencia visual**, no la integridad de la memoria.

> ⚠️ **El emulador NO reproduce el tearing.** `tick_frame()` avanza línea a
> línea para VBLANK y `SOLID_HIT`, pero el *render* es por frame completo: todo
> el frame usa el estado de la VRAM en el instante de `render()`. Un programa
> que respete VBLANK se ve idéntico al hardware; solo difiere si estás
> depurando un bug de tearing concreto, y entonces el emulador muestra una imagen
> «más limpia» que la placa real.

| Comportamiento | FPGA | Emulador |
|---|---|---|
| Escribir a mitad de frame corrompe la VRAM | ❌ no | ❌ no (igual) |
| Se pierde o mezcla una escritura | ❌ no | ❌ no (igual) |
| Tearing (mitad vieja / mitad nueva) | ✅ sí | ❌ **no**: frame entero con el valor nuevo |
| Escrituras ignoradas durante `init`/`SETUP` | ✅ sí | ✅ **sí** (`write_vram()` sale si `setup_busy_`) |

La excepción real de hardware sí está reproducida: mientras se inicializa el
core o dura un `SETUP` (`$D816`), las escrituras del CPU a la VRAM se
descartan, y `VIDEO_READY` (bit 4 de `$D803`) es lo que indica cuándo se puede
escribir. Los registros de scroll y paleta **no** pasan por esa protección y se
pueden escribir en cualquier momento.

> Fuente: `docs/07-MANUAL-PROGRAMACION.md` §1.1 y §6.2c del proyecto del FPGA
> (commits `0ae9253` y `b2aff50`). Las reglas de prioridad y transparencia entre
> sprites de aquel documento ya están descritas en [Sprites: gana el opaco de
> menor índice](#sprites-gana-el-opaco-de-menor-índice-y-caben-12-por-línea).

#### Estado inicial de la VRAM

Al arrancar, el core deja la VRAM en un estado **concreto** que conviene conocer,
porque hay zonas que el programa **no** posee:

| Zona | Estado tras el arranque |
|---|---|
| Tilemap (2048 celdas) | `$20` (tras un `SETUP`, a cero) |
| Atributos (2048 celdas) | a cero |
| Patrones **fondo** 0–7 | **8 tiles de demo** (tierra, césped, copa, tronco, nube, 2 piedras, matojo) |
| Patrones **fondo** `$20`–`$7F` | **fuente ASCII** (se expande de 1bpp a 2bpp) |
| Patrones **sprite 0–2** | formas de demo: cara, rombo y X |
| Patrones **sprite 3–127** | a cero |
| Paleta | los valores por defecto del manual §4; las paletas 4-7, copia de las 0-3 |

Un `setup` por `$D816` limpia tilemap, atributos, fondo 0–7 y **sprite 0–2**, y
vuelve a expandir la fuente.

> **Los patrones 0–2 no están reservados.** Los 64 (0–63) son utilizables: la
> única condición es **no asumir que 0–2 arrancan vacíos**. Si quieres usarlos,
> escríbelos con tu arte como cualquier otro. Un juego que carga todos sus
> patrones al arrancar puede usar el rango completo sin problemas.
>
> **Espera `VIDEO_READY`** (bit 4 de `$D803`) antes de escribir: durante el
> arranque y mientras dure un setup `$D816` (`BUSY` a 1) el core **ignora** las
> escrituras del CPU a la VRAM. El emulador reproduce ese bloqueo.
>
> Los **tiles de fondo 0–7** tienen el mismo caso: vienen con texturas de demo y
> se sobrescriben igual. Son los de la fase 2 del init (tierra, césped, copa de
> árbol, tronco, nube, dos piedras y matojo).
>
> ⚠️ **Un `setup` (`$D816`) borra ese arte:** recorre las mismas fases que el
> arranque pero escribiendo **ceros**, así que deja a cero los tiles de fondo
> 0–7 y los patrones de sprite 0–2. Si el juego los usa, **recárgalos después**
> del setup (el tilemap y los atributos también se limpian). Solo la fuente
> (`$20–$7F`) se re-expande.
>
> **La cara que aparece arriba a la izquierda al arrancar es normal.** El OAM
> arranca a cero, así que el sprite 0 queda en (0,0) con `Y=0 < 248` (activo) y
> el patrón 0, que es la cara. En un monitor real puede **no verse**, porque el
> overscan recorta la fila 0 (ver `08-TIPS-DESARROLLO.md` §1.9 del proyecto del
> FPGA). Es una diferencia de visualización, no de emulación: la ventana y
> `/screen.png` muestran los 320×240 completos, sin recorte. Desaparece en cuanto
> un programa hace `setup_video()` o escribe el OAM.

#### Color de la fuente (`$D818`)

El trazo de la fuente C64 no está fijado al blanco: `$D818` elige la **entrada
de paleta** que usa al expandir los glifos ASCII (`$20-$7F`).

| Valor | Trazo |
|---|---|
| `0` | invisible (no se pinta nada) |
| `1` | color 1 de la paleta del fondo |
| `2` | color 2 |
| `3` | color 3 — **valor de arranque**, el blanco de siempre |

Solo se usan los **2 bits bajos**. El software antiguo no nota el cambio porque
arranca en `3`.

> ⚠️ **Escribir `$D818` no repinta nada.** Los glifos ya están expandidos en la
> VRAM como patrones tile `$20-$7F`; el color se aplica al **re-expandir** la
> fuente, cosa que ocurre en el **SETUP (`$D816`)**. Es decir:
>
> ```asm
> sta $D818      ; color nuevo
> sta $D816      ; SETUP: re-expande la fuente (y limpia tilemap/atributos)
> ```
>
> Y ojo: ese SETUP **limpia toda la VRAM** (tilemap, atributos, fondo 0-7 y
> sprites 0-2). Por eso `$D818` sirve para fijar el color al arrancar el juego,
> no para cambiarlo en caliente a mitad de partida.

El emulador lo reproduce desde el mismo `cac7049` del core: `Video::font_color_`
con las máscaras `MASK_LO`/`MASK_HI` del RTL, y `make test` lo cubre.

#### Puntero de paleta: satura en 31

`$D813` fija el puntero y `$D815` escribe la entrada y lo incrementa. El
incremento **satura en 31**, como el `video_bus.vhd`: tras escribir la entrada
31, el puntero se queda ahí y reescribir no toca otra. Para volver al principio
hay que recargar `$D813`.

Antes el emulador envolvía a 0, lo que hacía la entrada **31 inalcanzable** y
que la escritura siguiente pisara `pal_bg(0)` (la entrada 0 del banco de fondo).
Si un programa escribía las 32 entradas, el fondo cambiaba en el emulador y no
en la placa.

> **Diferencia teórica conocida:** el hardware detecta la escritura de `$D815`
> por flanco (`pal_active`), así que necesita un ciclo con la señal baja entre
> dos escrituras. Con `clk_sys` a 6,75 MHz y un `STA` de 4 ciclos siempre hay
> margen, y el emulador escribe en todas. No se modela porque no hay evidencia
> de que un programa real escriba `$D815` en ciclos consecutivos.

#### Sprites: gana el opaco de menor índice, y caben 16 por línea

El core usa un *line buffer* de **16 entradas** (`NSL = 16`; antes 12):

1. Al empezar cada línea recorre el OAM y guarda los **primeros 16** sprites que la
   cruzan en Y. Los que están fuera de pantalla en X o son transparentes también
   ocupan hueco; los de `Y ≥ 248`, no.
2. En cada píxel se ve el sprite **opaco de menor índice**. Donde ese es color 0 se
   ve el siguiente, y si ninguno es opaco, el fondo (**transparencia entre sprites**).

`PRIO` (bit 5 de `FLAGS`) se aplica **después**, con el sprite ya elegido: uno opaco
con `PRIO=1` oculta a los de índice mayor aunque a él lo tape el fondo.

##### `OVERFLOW` (`$D803` bit 6)

Vale 1 cuando la línea física actual **o la anterior** llegan a **16 sprites** (con
16 exactos también, aunque no se pierda ninguno). Leer `$D803` no lo limpia. En
VBLANK informa **solo de la línea 239**; para otra línea hay que leerlo mientras se
dibuja. El emulador lo actualiza línea a línea, sincronizado con los ciclos de CPU.

> `make test` cubre los 11 casos del apéndice B.6 del manual del core
> (`test_casos_manual`).

#### Bandas de scroll

El corte **no se redondea** a filas de 8 píxeles: la línea lógica `R` es la primera de
la banda nueva. En la placa, su primera línea física usa aún la anterior; el emulador
genera 240 líneas y toma la segunda. La banda inferior funciona también sin superior
(`$D809 = $FF`).

#### `SOLID_HIT`: colisión sprite ↔ tile sólido

El bit 5 de `$D803` se activa si **algún sprite toca una celda marcada como
sólida** (bit 4 del atributo). Permite que el juego detecte paredes sin
duplicar el mapa en RAM.

El core lo calcula **una vez por frame, al entrar en el blanking vertical**
(`video_core.vhd`), recorriendo los 48 sprites (los 32-47 solo si `Y < 240`):

```
punto = (X + dx, Y + dy)        dx/dy del COLL_POINT (byte +4 del OAM)
celda = (punto_y/8) * 64 + (punto_x/8)
hay colisión si (atributo[celda] & $10)
```

Detalles que conviene conocer porque no son evidentes:

| Comportamiento | Explicación |
|---|---|
| **`COLL_POINT`** (byte +4) | Elige qué píxel del sprite se comprueba: `bits 2:0` = dx, `bits 5:3` = dy (0–7) |
| **`SCALE2X` escala el punto** | Con el sprite a 2×, `dx`/`dy` se duplican (y `7` pasa a `15`, no a `14`) |
| **Se aplica el scroll** | El punto se pasa a coordenadas de mundo antes de leer la celda (`cc645d3`) |
| **`Y ≥ 248` no excluye** | Desactiva el **dibujado**, pero el barrido recorre los sprites 0-31 igual |
| **No es sticky** | Se recalcula entero cada frame; `clear_stats` existe en el RTL pero no se usa |

> **Con scroll**, la celda que se lee es la misma que se ve bajo el sprite:
> `celda = ((punto_x + scroll_x)/8 mod 64) + ((punto_y + scroll_y)/8 mod 32)*64`.
>
> ⚠️ **Con split de raster hay una limitación del propio core.** El barrido usa
> **una única** señal de scroll, que se reescribe al cruzar cada banda. Como el
> barrido ocurre en el blanking (`v_cnt = 480`), y la banda superior no se
> restablece hasta `v_cnt = 524`, el valor que ve es el de la **última banda
> dibujada**: la **inferior** si está configurada, o el scroll normal si no hay
> split.
>
> El motivo de fondo es que **no hay un scroll válido para todos los sprites a la
> vez**: la señal es única y el barrido los recorre todos con el mismo valor.
> Con split activo, solo los sprites de esa última banda se comprueban contra la
> celda correcta.
>
> **Recomendación:** no usar `SOLID_HIT` con split de raster. El emulador
> reproduce el comportamiento del hardware; no lo corrige, porque hacerlo exige
> guardar la banda de cada sprite en el line buffer (un cambio de core).

> Ejemplo: `COLL_POINT = $24` es el centro (4,4); `$3C` el pie (4,7); `$27` el
> borde derecho (7,4). Para que la colisión avise **antes** de incrustarse en
> una pared, pon el punto en el borde que avanza.

> El emulador lo reproduce en `Video::barrido_colision()`, y `make test` cubre el
> punto de colisión, el escalado 2×, el scroll, y el caso de sprites
> deshabilitados.

**Cómo inspeccionarlo sin cruzar capturas.** `/state.txt` expone el scroll y la
celda que consulta cada sprite, así que no hace falta correlacionar `/screen.png`
con el OAM (peticiones distintas, no atómicas):

```
VIDEO ($D800-$D818):
  scroll: x=0 y=74
  bandas: sin split
  scroll de la colision: x=0 y=74  (ultima banda dibujada)
  SOLID_HIT: 0
  sprites con celda de colision (X,Y,tile -> celda, solida):
    (el barrido recorre los 32, aunque Y>=248 no los dibuje)
    sprite  0: X=148 Y=120 tile= 3 -> celda  530  SOLIDA
```

La vista de texto de `/vram.txt` también aplica el scroll, así que muestra lo
que se ve en pantalla y no siempre la esquina (0,0).

#### `SCALE2X` duplica, no compone cuadrantes

El bit 4 de `FLAGS` dibuja el sprite a 16×16 **leyendo un único patrón**: cada
fila y columna sale dos veces. No lee `TILE+1/+2/+3`, así que no sirve para
armar un dibujo de 16×16 con cuatro patrones distintos; para eso se usan cuatro
sprites de 8×8. El emulador hace lo mismo.

#### Detalles que confunden al programar

1. **La fuente solo dibuja `$20-$7F`.** No hay caracteres de bloque (`╔═║▓`):
   los marcos se hacen con `+ - | =`.

2. **Cada celda tiene 2 colores útiles**: fondo (color 1) y tinta (color 3).
   El color 0 es transparente y el 2 no lo usa la fuente.

3. **`BG_COLOR` comparte entrada con paleta 3 / color 3.** Es `pal_bg(15)`.
   Usar `VC_BGPAL_3` para texto visible hace que `vc_set_bgcolor()` lo pise y el
   texto quede **invisible** (mismo color que el fondo).

4. **La paleta sobrevive al reset del CPU.** Si un programa anterior la
   redefinió, el siguiente hereda esos colores. Hay que fijar las entradas que
   se usen al arrancar, sin confiar en los presets.

5. **Tamaño del `attr`**: el campo de paleta son los bits **1:0** (4 paletas de
   fondo); los bits altos no los usa el render del fondo.

### GPIO

Puerto 1 = **joystick Atari (DB9)**, puerto 2 = **6 LEDs** del Tang Nano 9K.

Ambos son activos en bajo y **bidireccionales**, como en el `Board.vhd`: un bit
configurado como salida en `$C002`/`$C003` devuelve el valor escrito; uno
configurado como entrada (`1`) devuelve el pin. Al arrancar, y tras el reset,
los cuatro registros valen `$FF` (todo entradas). El monitor cambia el puerto 2,
así que el programa debe poner a entrada los bits del joystick.

#### Mapa del joystick

El joystick ocupa los **5 bits altos** del puerto 1, y el **segundo botón**
(`joy_btn2`, pin 35 con *pull-up*) entra por el bit 2. Los bits 0-1 no se usan
para el joystick:

| Señal | Bit | Máscara | Pin Tang Nano 9K |
|---|---|---|---|
| derecha | 3 | `0x08` | 40 |
| izquierda | 4 | `0x10` | 34 |
| abajo | 5 | `0x20` | 33 |
| arriba | 6 | `0x40` | 30 |
| fuego | 7 | `0x80` | 29 |
| fuego 2 (`fire2`) | 2 | `0x04` | 35 |

En reposo los bits 2-7 valen 1 (**`0xFC`**); pulsar pone a **0** el bit
correspondiente. Un programa que sólo use el joystick clásico puede seguir
poniendo a entrada sólo los bits 3-7; el que quiera el botón 2 debe poner
también el bit 2 de `$C002` a entrada.

Esto coincide con lo que espera el software de la plataforma (ver
`JOYSTICK-INTEGRACION.md` del proyecto Pacman).

#### Controles de la ventana

El teclado del PC tiene **dos destinos**, y los elige un selector en el panel
(`UART` / `JOY`, junto al de codificación). Por defecto va a `UART`.

| Acción | Teclado en modo `UART` | Teclado en modo `JOY` | Mando conectado al PC |
|---|---|---|---|
| Escribir en el monitor | Sí (ver abajo) | — | — |
| Mover | — | Cursores o **WASD** | Stick izquierdo o cruceta |
| Fuego | — | **Espacio**, Z, Ctrl izq. o Intro | B, X, Y, hombros o gatillos |
| Fuego 2 (bit 2) | — | **X** o Shift izq. | **A** (el botón de saltar en los mandos de Xbox) |
| Pulsadores `$C005` (BTN_A / BTN_B) | **F1** / **F2** | **F1** / **F2** | Back / Start |
| Cambiar de vista (normal / solo vídeo / completa) | **F11** o Alt+Intro | **F11** o Alt+Intro | Clic en la pestaña del margen |
| Volver a la vista normal | **Esc** o clic derecho | **Esc** o clic derecho | — |

`F11`, `Alt+Intro` y `Esc` funcionan en los dos modos: nunca te quedas sin salir.

#### El joystick por HTTP

El puerto 1 también se maneja por HTTP, sin PuTTY ni mando. Es la vía cómoda
para un agente, porque no compite con el UART del programa:

```bash
curl "http://localhost:8080/joy?press=left,fire&hold=200"
curl "http://localhost:8080/joy?release=1"
```

Botones: `up`, `down`, `left`, `right`, `fire` y `fire2` (alias `b2`: el
segundo botón, bit 2), separados por comas. `hold` es
la duración en ms (máx. 5000); **sin `hold` el botón queda apretado** hasta
`release=1` o hasta el siguiente `press`.

> **Se combina con la ventana.** Una pulsación por HTTP y otra del mando o del
> teclado (`JOY`) se **suman**: vale cualquiera de las dos, no hay que elegir.
>
> **El programa debe leer el joystick.** Si no llamó a `joy_init()` (bits 3-7 de
> `$C002` a entrada), la respuesta trae un `AVISO:` y el juego no reacciona.

Detalles y ejemplos: [`GUIA-AGENTES.md`](GUIA-AGENTES.md#joy-mover-el-joystick-sin-pasar-por-el-uart).

#### Escribir comandos sin PuTTY

Con el selector en `UART`, el teclado de la ventana se comporta **como el cable**
RS-232: cada tecla entra por el mismo camino que PuTTY o `/uart?cmd=`. Sirve para
llevar el monitor sin abrir PuTTY y también para los programas que leen del UART
(por ejemplo, los menús de una demo).

```bash
./emulador.exe rom/monitor.bin 4000 tarjeta.img --debug
# con la ventana delante, en modo UART:
>ls               ← escrito con el teclado del PC
Archivos: ...
```

- Intro manda `\r` (lo que espera el monitor), Retroceso `0x08` y Tab `\t`. Los
  acentos y los símbolos los resuelve SDL, así que llegan bien.
- Pulsa el selector y quedará en `JOY`: entonces el teclado mueve el joystick y
  **no** manda nada al UART. Es lo que se usa para jugar sin mando.
- El **mando físico sigue funcionando siempre**, en los dos modos.
- Si un programa lee WASD por el UART, pon `UART` y funcionará: por eso el
  destino es un selector y no una lista de teclas fija (WASD al joystick sería
  ambiguo).

Redimensionar y maximizar: ver "Agrandar la ventana / pantalla completa" más
abajo; en ambos casos solo crece el vídeo.

Las dos fuentes **conviven en el joystick**: con el selector en `JOY`, un mando
físico y el teclado cuentan a la vez; si mantienes una dirección con el mando y
pulsas otra tecla, ambas cuentan, y soltar una no anula la otra. Cualquier mando
que reconozca SDL sirve (Xbox, DualShock, genéricos), y se puede enchufar con el
emulador en marcha.

#### Comprobar que las pulsaciones llegan

`/state.txt` muestra el puerto 1 tal como lo lee la CPU:

```
  dir1/dir2: 00 / C0 (1 = entrada)
  puerto1: E8  joy=LEFT  (bits 3-7 configurados de entrada)
```

Si pone `NO son entrada: el juego no ha llamado a joy_init()`, el programa no
ha configurado los pines del puerto 1, y leerá siempre el registro de salida
(`0x00`) en vez del joystick. Es el error más común al integrar el mando.

#### Disposición de la ventana

La ventana tiene dos zonas:

```
+---------------------------+-------------------------------+
| PANEL DE DEPURACIÓN       |                               |
|  [ placa Tang Nano 9K ]   |                               |
|  [    6 LEDs          ]   |      vídeo 320x240 x N        |
|  [ puerto 1 (pines)   ]   |                               |
|  [ terminal del UART  ]   |                               |
+---------------------------+-------------------------------+
```

- **Izquierda:** el "banco de trabajo" de depuración. Arriba la placa con sus
  6 LEDs; debajo, el estado de los pines del puerto 1; por último, el terminal
  del UART. Los módulos se apilan, así que añadir otro es dibujarlo debajo.
- **Derecha:** el framebuffer del Core de Vídeo, escalado ×N y alineado arriba.

Todo lo que muestra el panel es de **solo lectura**: refleja el estado de la
máquina, nunca manda nada hacia la emulación. La única excepción es el teclado,
y solo en modo `UART`: entonces sus teclas van al UART, igual que el cable (ver
«Escribir comandos sin PuTTY»).

Si la ventana no cabe en la pantalla (1366×768, portátiles con DPI alto), se
reduce la escala del vídeo a ×2 automáticamente; el panel lateral nunca baja.

#### Vistas: normal / solo video / pantalla completa

La ventana tiene **tres modos**, que se recorren con el **botón del margen** del
vídeo (la pestaña que aparece junto a la esquina superior izquierda del
framebuffer, fuera de la pantalla de juego), con **F11** o con **Alt+Intro**:

| Modo | Qué se ve | Para qué |
|---|---|---|
| **Normal** | panel (LEDs, puerto 1, consola) + vídeo | depurar |
| **Solo vídeo** | solo el vídeo, grande, dentro de la ventana | jugar sin salir del escritorio |
| **Pantalla completa** | solo el vídeo, a pantalla completa | jugar |

- **Clic izquierdo** en la pestaña: pasa al siguiente modo.
- **Clic derecho** en cualquier punto: vuelve a **Normal**.
- **Esc**: vuelve a **Normal** desde los otros dos modos.
- La pestaña está **en el margen**, no encima de los píxeles del juego: nunca
  tapa lo que se está viendo.
- En los modos sin panel, el vídeo usa **toda la ventana** y se escala al mayor
  factor entero que quepa (×4 = 800×600 en 1536×864).

Se puede arrancar directamente en pantalla completa:

```bash
EMU_FULLSCREEN=1 ./run.sh
```

En **Normal**, el panel se lleva solo lo necesario para las 80 columnas de la
consola y **todo el resto es para el vídeo**, escalado al mayor factor entero que
quepa (en una pantalla 1536×864 sale ×3, 960×720). Si no cabe a escala entera, se
estira manteniendo la proporción 4:3.

Al maximizar la ventana o arrastrar los bordes en modo Normal, solo crece el
vídeo: el panel conserva su tamaño. Si se reduce el alto, el vídeo baja de
escala antes que cortarse.

#### LEDs

Puerto 2, activos en bajo (`1` en `leds()` = encendido). Se dibujan en el panel
lateral, arriba, con forma de placa y la etiqueta **`LEDS`** a su izquierda
(fuera de la placa, en el margen del panel): son los 6 LEDs del Tang Nano 9K,
en el mismo orden que en la FPGA.

El **SID player** los usa como VU meter: lee las envolventes del SID en `$D41D`
(voz 1), `$D41E` (voz 2), `$D41C` (voz 3) y `$D41F` (máximo de las tres) y
escribe la barra en `$C001`. Puedes verificar ambas cosas en `/state.txt`:

```
  puerto 2 ($C001) - 6 LEDs:
    valor leido: E0  direccion: C0
    LEDs encendidos: 1F  [.#####]  (bit5 = LEFT ... bit0 = RIGHT)
SID ($D400-$D41F):
  envolventes: ENV1=114 ENV2=181 ENV3=  0 MAX=181  ($D41D/$D41E/$D41C/$D41F)
```

#### Módulo SD (gestión de archivos en caliente)

El panel tiene un **módulo SD** fijo, entre el puerto 1 y la consola, con el
listado de la tarjeta y sus acciones. Todo es **clicable con el ratón**:

```
  SD                               [RESET] [Montar] [Remontar] [+ Añadir]
  JUEGO.BIN      14043           [RUN] [REN] [DEL]
  TETRIS.BIN     13626           [RUN] [REN] [DEL]
  ...
```

- **`RESET`**: es el **botón de reset de la placa**: reinicia la CPU, el UART, el timer,
  el GPIO, el SID, el scroll y las bandas, y relanza el init del vídeo. Se conservan la
  RAM, el OAM, las paletas y el flag de `$C004`. Es la salida cuando un programa se
  cuelga o no lee el UART. Descarta también la entrada pendiente del UART.
- **`RUN`**: **carga el programa y lo ejecuta** sin abrir PuTTY. Abre un cuadro
  con la **dirección de carga en hexa** (`0800` por defecto, seleccionada para
  teclearla directamente); **Enter** o **`Aceptar`** arranca. Equivale a
  reiniciar la máquina y teclear en el monitor `LOAD <nombre> <dir>` y luego
  `R <dir>`.
- **`+ Añadir`**: abre el selector de archivos de Windows; el elegido se escribe
  en la imagen SD **sin reiniciar** el emulador, con su nombre de archivo.
- **`REN`**: renombra esa fila. Abre un cuadro con el nombre **seleccionado**
  (teclear lo reemplaza); **Enter** o **`Aceptar`** confirman, **Esc** o
  **`Cancelar`** lo dejan como estaba.
- **`DEL`**: primer clic, el botón se pone en rojo como **`SEG`** pidiendo
  confirmación; el segundo borra. Un clic en otro sitio cancela.
- **`Remontar`**: manda `sd` al monitor para que **relea el directorio**.

> **`RUN` reinicia la CPU a propósito.** Tras lanzar un juego, la CPU ya no está
> en el monitor: está ejecutando el programa, que **no lee el UART**. Un segundo
> `LOAD` se quedaría en la FIFO del puerto serie sin que nadie lo leyera (lo que
> hacía que "el segundo botón no cargara"). Por eso `RUN` hace siempre:
>
> 1. **reset de la placa** (lo mismo que el botón `RESET`),
> 2. **vacia la FIFO de entrada del UART** (si no, los comandos viejos llegarían
>    de golpe al monitor nuevo),
> 3. manda `LOAD <nombre> <dir>`,
> 4. manda `R <dir>` **~0,8 s después**, cuando el monitor ya ha arrancado, ha
>    montado la SD y ha cargado el archivo.
>
> Consecuencia práctica: **`RUN` pierde el estado** de lo que estuviera corriendo
> (RAM y periféricos vuelven al arranque); lo que haya en la SD, no. Es lo que se
> quiere al probar un programa, pero no sirve para "cargar encima" de otro.
>
> **La dirección** se valida: hexa de 1 a 4 dígitos, y **`0000`-`7FFF`**, que es
> la RAM de 32 KB. Fuera de ese rango el emulador lo rechaza y lo dice por la
> consola de diagnóstico, sin tocar la máquina.

> **El monitor cachea el listado.** Los cambios en la imagen son inmediatos,
> pero el firmware 6502 sigue viendo la lista vieja hasta que se re-monta. La
> ventana lo hace **automáticamente** tras cada añadir, borrar y renombrar; el
> botón `Remontar` queda por si la tarjeta se toca por fuera (herramientas,
> `sd_tool.py`, otro emulador o la propia CPU).

El módulo tiene **alto variable**: con la tarjeta vacía ocupa una fila de aviso
y crece con los archivos de la tarjeta (con barra de desplazamiento si no caben). La ventana
crece o encoge con él para que la consola de 24 filas no se recorte nunca.

> **Si la ventana no cabe en la pantalla** (portátil con DPI alto, o muchos
> archivos en la tarjeta), la consola de 24 filas **tiene prioridad**: se recorta
> la lista de la SD y se navega por ella con la **rueda del ratón** encima del
> módulo. Antes crecía el módulo y la última fila de la consola — con el cursor —
> quedaba por debajo del borde de la ventana.

Eqiuvalente por HTTP (ver [Herramientas de SD](#7-herramientas-de-sd)):
`/sdcard/ls`, `/sdcard/write`, `/sdcard/delete`, `/sdcard/rename`.

#### Terminal del UART en la ventana

La consola del panel es un **emulador de terminal** de verdad (80x24), no un
volcado de texto. Refleja la salida del UART como lo vería PuTTY, con colores y
glifos de caja.

##### Qué interpreta

| Secuencia | Efecto |
|---|---|
| `CR` `LF` `BS` `TAB` | Control de línea habitual |
| `ESC[H` / `ESC[f` | Posicionar el cursor (fila;columna) |
| `ESC[A/B/C/D` | Mover el cursor arriba/abajo/derecha/izquierda |
| `ESC[G` | Columna concreta |
| `ESC[J` / `ESC[K` | Borrar pantalla / borrar línea (modos 0, 1, 2) |
| `ESC[X` | Borrar N caracteres |
| `ESC[<n>m` | Colores 30-37/40-47/90-97/100-107, negrita, inverso, `38;5;n` |
| `ESC[?25l/h` | Ocultar / mostrar cursor |

Lo que no interpreta (no lo usa este firmware): regiones de scroll, ratón,
consultas de estado del cursor y ANSI de 24 bits (se aproxima a 16 colores).

##### CP437 y Unicode: los bloques y marcos

El sistema es CP437 y el panel dibuja una tabla CP437 de 8x16. Los bytes
`0x80`-`0xFF` se interpretan **siempre** como UTF-8 si forman una secuencia
válida (`E2 99 9E` = `♞` ocupa **una** celda, no tres), de modo que la rejilla
ocupa siempre lo mismo y `/console.txt` no cambia según el modo del panel. Si
los bytes no forman una secuencia válida, se pintan tal cual como CP437.

Lo que cambia con el botón es solo el **dibujo**:

##### El selector CP437 / UTF-8

Unos bytes no dicen si son CP437 o UTF-8. El mismo `0xDB 0xB3` es `█│` en CP437
**y** una secuencia UTF-8 válida, así que el terminal no puede adivinarlo y
elige: **si la secuencia es válida, es UTF-8**.

En la cabecera del módulo de consola hay un **botón que cambia solo el dibujo**:

```
Tang Nano 9K - 6502 @ 3.375 MHz              [CP437]   ← clic → [UTF-8]
```

- **`CP437`** (por defecto): cada celda se pinta con la fuente de 256 glifos.
  El texto clásico (Tetris, editor, monitor) se ve exactamente igual.
- **`UTF-8`**: si la celda tiene un punto de código con glifo en la fuente
  Unicode, se usa ese. Es lo que permite ver fichas de ajedrez y flechas.

Se cambia **en caliente**, sin reiniciar. `/console.txt` y la geometría de la
rejilla **no dependen del modo**: un byte por celda, siempre.

Los glifos de este modo salen de una segunda fuente embebida
(`src/terminal/font_unicode.h`, generada por `tools/gen_font_unicode.py`) que
cubre estos rangos:

| Rango | Qué incluye |
|---|---|
| `U+00A0–U+00FF` | Acentos y símbolos latinos |
| `U+2190–U+2195` | Flechas |
| `U+2500–U+257F` | Marcos de caja (los de las interfaces de texto) |
| `U+2580–U+259F` | Bloques y tramados |
| `U+25A0–U+25CF` | Formas geométricas |
| `U+2654–U+265F` | Fichas de ajedrez |

Un carácter fuera de esos rangos se dibuja con el byte CP437 de la celda (una
sola celda siempre, la rejilla nunca se desalinea). La fuente base está en
`src/terminal/font_cp437.h` (256 glifos de 8x16, generada por
`tools/gen_font_cp437.py`).

Por el cable **no cambia nada**: el UART sigue moviendo los mismos bytes. Esta
decodificación es solo para el panel de la ventana y `/console.png`.

> **`/console.txt` es siempre CP437 canónico**: 80 bytes por línea, uno por
> celda, idéntico en los dos modos. Es lo que hay que usar para comparar byte a
> byte o para leer la salida de un programa.

##### Geometría y scrollback

- La rejilla es **fija de 80x24**, lo que asumen los programas del sistema.
- Lo que sale por arriba se guarda en un **historial** (`TerminalState::historial()`),
  hasta 1000 líneas.
- La ventana crece en alto lo necesario para que quepan las 24 filas.

**Desplazarse por el historial:**

| Acción | Cómo |
|---|---|
| Subir / bajar | **Rueda del ratón** sobre la consola (3 líneas por muesca) |
| Una pantalla | **RePág** / **AvPág** |
| Al principio del historial | **Inicio** |
| Volver al fondo | **Fin** |

- La rueda solo actúa si el cursor está **encima de la consola**.
- Mientras estás desplazado aparece un **`HIST N`** en ámbar en la cabecera de
  la consola, con las líneas que llevas retrocedidas, y **el cursor de texto no
  se pinta** (mirando el historial no hay cursor, como en cualquier terminal).
- **No hay historial hasta que la consola se llena:** las 24 primeras líneas
  caben en pantalla y no se guardan. Si la consola aún no ha soltado líneas por
  arriba, la rueda no se mueve (y el emulador lo avisa por su consola de
  diagnóstico).
- Escribir no te devuelve al fondo: te quedas donde estés, así no pierdes lo que
  estabas leyendo. Pulsa **Fin** para volver a lo que llega en vivo.

> Las teclas de scroll funcionan en los **dos modos** de teclado (`UART` y `JOY`):
> no compiten con nada, porque el monitor no las usa.
> El historial **no** cambia lo que sirve `/console.txt`, que sigue siendo la
> rejilla de 80x24 en vivo.

##### Entrada de teclado

La consola **nunca escribe hacia la emulación por su cuenta**: solo refleja lo
que la CPU ya transmitió, y observa los bytes **sin consumir** la FIFO, así que
PuTTY sigue recibiendo lo mismo si está conectado.

Lo que llega al UART es el **teclado del PC**, y solo si el selector del panel
está en `UART` (ver «Escribir comandos sin PuTTY»):

- En `UART`, cada carácter tecleado entra por `enqueue_rx`, el mismo camino que
  PuTTY o `/uart?cmd=`. Intro manda `\r`, Retroceso `0x08` y Tab `\t`.
- En `JOY`, el teclado es del joystick y no manda nada al UART.
- `F11` / `Alt+Intro` / `Esc` funcionan siempre (nunca te quedas sin salir).

##### Capturarla

```bash
curl http://localhost:8080/console.txt                   # 80x24 en texto
curl -o consola.png "http://localhost:8080/console.png?scale=2"
```

##### Probarlo

```bash
make test                     # pruebas del intérprete (no necesitan SDL)
./test_terminal.exe ROM.bin   # además interpreta un binario y muestra el resultado
```

`make test` prueba también CPU, timer, UART, SD y reset (`test_perif`), el vídeo
(`test_video`) y el GPIO. Del terminal cubre CRLF, `ED`/`EL`/`ECH`, SGR, cursor, scroll, CP437, secuencias
desconocidas, TAB/BS y auto-wrap.

#### Añadir módulos al panel lateral

Todo el panel lo pinta `EmuWindow::present()` en `src/emu_window.cpp`, con un
cursor vertical `y` que va bajando:

```cpp
int y = 12;                 // cursor dentro del panel lateral
// ... módulo 1: placa + LEDs (usa `y`, y `y += alto`)
// ... módulo 2: terminal    (usa `y` y baja hasta el borde inferior)
```

Para añadir un módulo nuevo basta con dibujarlo en el rectángulo
`{8, y, panel_w_ - 16, alto}` y hacer `y += alto + separación`. El terminal
toma lo que sobre hasta el borde inferior, así que conviene poner los módulos
nuevos **antes** de él (arriba) o reducir su alto.

---

## 10. Depurar un programa paso a paso

### Cargar y ejecutar

En el terminal (PuTTY, Raw, `localhost:4000`):

```
load JUEGO.BIN 0800
r 0800
```

**La dirección importa.** Debe coincidir con la de enlace del binario; si no, el
programa ejecuta basura sin avisar. Cómo saberla:

| Programa | Dirección |
|---|---|
| Pacman, Tetris de consola | `0800` |
| **SID player** | **`2700`** (ver `config/programa.cfg` del proyecto) |

Síntoma típico de cargarlo mal: **no aparece nada** por el terminal, el proceso
parece colgado y la pila (`/ram.bin?start=256&len=256`) se llena de bytes de
código repetidos (`A9 3F A9 3F …`).

### Ver qué se está dibujando

Abre `http://localhost:8080/` en el navegador. La vista se actualiza sola.

Desde código o desde una IA, descarga la captura:

```bash
curl -o pantalla.png http://localhost:8080/screen.png
```

### Si la pantalla sale en blanco o azul

El azul uniforme (`RGB(68,136,204)`) **es correcto** cuando no hay programa
cargado: es el color de fondo por defecto de la paleta. Lo que hay que mirar es
si hay programa y sigue azul.

1. Comprueba `http://localhost:8080/vram.txt` o `/state.txt`:
   - **`tiles escritos: 0 de 2048`** → el programa no llegó a escribir la VRAM.
   - **Tilemap con datos pero no se ve** → revisa atributos/patrones.
2. Comprueba que el programa no se quede esperando VBLANK:
   - el emulador genera VBLANK a **59,94 Hz** (16,683 ms) con la duración real
     de 45 líneas; `$D803` bit 4 (VIDEO_READY) está a 1 desde el arranque.
3. Comprueba que cargaste el binario en la dirección correcta (ver arriba).

### Si el juego va demasiado rápido

El programa probablemente cuenta frames esperando VBLANK. Si el emulador
genera más frames de los que toca, todo el juego acelera **de forma uniforme**.

Es un fallo del emulador, no del programa: el VBLANK debe ir atado al reloj de
pared a 59,94 Hz. Ver §9 *Ritmo de barrido*.

### Si el joystick no responde

Mira el puerto 1 en `/state.txt`:

```
  puerto 1 ($C000) - joystick Atari:
    valor leido: F8  direccion: F8
    ...
    pulsado: ninguno  (activo en bajo)
```

- `direccion: 00` + el aviso de `joy_init()` → el programa no configuró los
  bits 3-7 como entrada. En el hardware leería el registro de salida (0).
- `valor leido` cambia al pulsar pero el juego no reacciona → revisa el mapeo
  de bits del programa (derecha=bit3, izquierda=bit4, abajo=bit5, arriba=bit6,
  fuego=bit7).

### Si los LEDs no se encienden

Los LEDs del puerto 2 son **activos en bajo**: escribir `0x00` en `$C001`
enciende los seis. `/state.txt` muestra el registro y la barra:

```
  puerto 2 ($C001) - 6 LEDs:
    valor leido: E0  direccion: C0
    LEDs encendidos: 1F  [.#####]
```

Si `LEDs encendidos` es `00` y el programa escribe en `$C001`, comprueba que no
escribe `0xFF` (todos apagados).

### Si el texto sale raro

Los tiles `$20-$7F` traen la fuente C64 por defecto. Si tu programa define sus
propios patrones, asegúrate de escribir **ambos planos** (`$80` y `$A0`): dejar
solo el plano 0 hace que el color sea el 1 en vez del 3.

### Si el audio no suena

1. Mira la línea de arranque: debe decir `Audio: 48000 Hz, SDL2`.
2. `Audio: sin SDL2` → falta el paquete o la DLL.
3. `WASAPI can't initialize audio client` → el dispositivo por defecto no vale
   (típico con dispositivos virtuales de Steam). Fuerza uno:
   ```bash
   EMU_AUDIO_DEVICE="Altavoces (Realtek(R) Audio)" ./run.sh
   ```
4. Graba a WAV con `EMU_WAV=out.wav` y comprueba si la señal existe.

### Si el SID player no encuentra ficheros

Debe estar compilado con el `romapi.h` **actual** (el de
`monitor_6502_TN-9k_16k/include/romapi.h`). Con la versión vieja,
`rom_mfs_open()` no escribe el puntero en `$F4-$F5` y siempre responde
"Archivo no encontrado". El `SIDPLAY.BIN` de la carpeta `sdcard/` ya está recompilado.

---

## 11. Solución de problemas

| Síntoma | Causa | Solución |
|---|---|---|
| `Uso: emulador.exe <rom.bin>` | Falta el argumento de ROM | `./run.sh` o pasa `rom/monitor.bin` |
| `Error SD: 03` al arrancar | No se pasó imagen de SD | añade `tarjeta.img` como 3.er argumento |
| Prompts `>` duplicados | `Local line editing` en `Auto` | ponlo en **Force off** |
| `[4;1H` literal en pantalla | El programa usa ANSI y el terminal en Raw no lo interpreta | es un programa de consola; usa una sesión que soporte ANSI, o es simplemente su salida |
| No se ve la ventana | SDL2 no disponible | `pacman -S mingw-w64-ucrt-x86_64-SDL2` y recompila |
| Audio entrecortado | Colchón insuficiente o mucha carga | sube `AUDIO_TARGET_MS` en `src/main.cpp` (por defecto 25) |
| **El sonido va por detrás del vídeo** | Dispositivo virtual (Steam, Nahimic) | fija uno físico: `EMU_AUDIO_DEVICE="Altavoces (Realtek(R) Audio)"` |
| El juego va **demasiado rápido** | El VBLANK no sigue el reloj de 59,94 Hz | ver §9 *Ritmo de barrido* |
| El joystick no responde | El programa no llamó a `joy_init()` | `/state.txt` lo dice en el puerto 1 |
| Los LEDs no se encienden | Programa escribe `$C001` con bits a 1 | activos en bajo: 0 = encendido |
| `make` falla con `Permission denied` | El `.exe` está en ejecución | `taskkill //F //IM emulador.exe` |
| El puerto 4000 está ocupado | Otra instancia | `./run.sh 4001` |
| `make` no encuentra SDL2 | Ruta distinta a la esperada | `make SDL2_PREFIX=C:/msys64/ucrt64` |

---

## 12. Estructura del proyecto

```
src/
  main.cpp             bucle principal (3.375 MHz reales), audio, ventana, debug
  cpu_6502.h/.cpp      CPU 6502, 151 opcodes
  cpu_cycles.h         tabla de ciclos por opcode
  bus.h/.cpp           mux de dispositivos + IRQ combinada
  ram_rom.h/.cpp       RAM 32 KB + ROM 16 KB + vectores
  uart.h/.cpp          UART $C020-$C023 (FIFO, entrega a ritmo serial)
  spi_sd.h/.cpp        bridge SPI $C040-$C047
  math_unit.h/.cpp     multiplicador/divisor $C050-$C05F
  sd_card.h/.cpp       tarjeta SD + FAT16/FAT32
  timer.h/.cpp         timer/RTC $C030-$C03F (con latch)
  sid.h/.cpp           SID sobre reSIDfp $D400-$D41F
  gpio_uart.h/.cpp     GPIO $C000-$C003 (joystick + LEDs)
  audio.h/.cpp         salida de audio SDL2 (ring buffer + colchón)
  emu_window.h/.cpp    ventana: vídeo escalado + panel lateral (LEDs, puerto 1, terminal UART)
  tcp_server.h/.cpp    UART <-> socket TCP
  debug_server.h/.cpp  servidor HTTP de depuración
  debug_dump.h/.cpp    PNG sin dependencias + volcados de texto
  video/
    video.h/.cpp       motor del Core de Vídeo (tiles, sprites, scroll, paletas)
    font_c64.h         fuente C64 generada desde el VHDL
    render.cpp         puente para el renderer

  terminal/
    terminal_state.h/.cpp  emulador de terminal 80x24: ANSI + CP437/UTF-8
    font_cp437.h           fuente CP437 de 256 glifos (generada)
    font_unicode.h         fuente Unicode de los rangos que CP437 no cubre
                           (acentos, marcos, bloques, fichas...), generada

third_party/residfp/   núcleo reSIDfp de VICE (audio)

tools/
  gen_font.py          regenera font_c64.h desde font_data.vhd
  gen_font_cp437.py    regenera font_cp437.h (los 256 glifos de CP437)
  gen_font_unicode.py  regenera font_unicode.h desde un .ttf (DejaVu Sans Mono)
  test_terminal.cpp    pruebas del intérprete de terminal (make test)
  extract_rom.py       extrae la ROM de un rom.vhd
  sd_tool.py           list / info / inject / extract / delete / format
  diag_rx.cpp          diagnóstico del bucle de entrada del monitor
  emu_agent.py         lanza/controla el emulador desde scripts o agentes

docs/
  GUIA-USO.md          esta guía
  GUIA-AGENTES.md      para agentes de IA: qué capturar y qué evitar
  PROCEDIMIENTOS.md    cómo se depuró cada periférico (mediciones y trampas)
  PUTTY-SETUP.md       configuración del terminal
  img/                 capturas

rom/monitor.bin        ROM del monitor v3.3.0 (16 KB)
tarjeta.img            imagen FAT16 de 16 MB

run.sh / run.bat       lanzadores
Makefile               compilación (detecta SDL2 y copia la DLL)
```

---

## Referencias del hardware

| Documento | Ubicación |
|---|---|
| Manual de programación (vídeo, registros) | `../fpga-6502-16k/docs/07-MANUAL-PROGRAMACION.md` |
| UART | `../fpga-6502-16k/src/uart.vhd`, `uart_wrapper.vhd` |
| Timer | `../fpga-6502-16k/src/timer_rtc.vhd` |
| SPI | `../fpga-6502-16k/src/spi_wrapper.vhd` |
| Vídeo | `../fpga-6502-16k/src/hdmi/*.vhd` |
| Source del monitor | `../monitor_6502_TN-9k_16k/` |
| Sistema de archivos (FAT) | `../monitor_6502_TN-9k_16k/src/fat.s` |
| Driver SD | `../sdcard-spi-6502-cc65/` |
| SID player | `../Sidplayer_4mon/` |
| Núcleo reSIDfp | `../svn-mirror/vice` |
