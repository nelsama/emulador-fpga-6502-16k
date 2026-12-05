# Guía para agentes de IA

Este documento es para **agentes automáticos** (o cualquier herramienta) que
usen el emulador para desarrollar y depurar software del `fpga-6502-16k`.

Responde a una pregunta: *¿qué puede ver un agente del estado de la máquina y
cómo, sin abrir la ventana ni leer una captura a ojo?*

La guía de uso completa está en [`GUIA-USO.md`](GUIA-USO.md). Lo que el
programa depurado **no** debe hacer (y que hace que el emulador «no conteste»)
está en [`RESTRICCIONES-SOFTWARE.md`](RESTRICCIONES-SOFTWARE.md): un juego que no
lee el UART no atiende `Q`, y encadenar `LOAD` y `R` sin esperar los pierde.

---

## 1. Hay dos pantallas distintas

Es lo primero que hay que entender, y el error más común:

| Superficie | La usa | Cómo verla | Contenido |
|---|---|---|---|
| **Core de Vídeo** (VRAM) | juegos gráficos (Pac-Man, Tetris gráfico, River Raid) | `/screen.png`, `/vram.txt` | tiles, sprites, scroll, paletas |
| **Consola** (UART) | programas de terminal (Tetris de consola, editor, monitor) | `/console.txt`, `/console.png` | texto 80×24, colores ANSI, CP437 |

**Son independientes.** Un juego gráfico no escribe en la consola (salvo mensajes
de depuración), y un programa de terminal no dibuja en la VRAM. Si tu programa
"no se ve", comprueba primero **en cuál de las dos debería aparecer**.

---

## 2. Arranque y control

```bash
python tools/emu_agent.py start          # lanza desacoplado y espera a que responda
python tools/emu_agent.py load PACMAN.BIN 0800
python tools/emu_agent.py run 0800
python tools/emu_agent.py screenshot pantalla.png
python tools/emu_agent.py state          # /state.txt
python tools/emu_agent.py stop
```

El servidor de depuración solo se activa con `run_debug.*` o `--debug`
(`--debug=PUERTO` para otro puerto). Escucha en **`http://localhost:8080`**.

### ⚠️ Hay que ejecutarlo FUERA del sandbox

**El emulador no funciona dentro de un sandbox de ejecución.** No es un fallo
del emulador: necesita cosas que un sandbox de terminal normalmente bloquea.

| Necesita | Por qué | Qué pasa en el sandbox |
|---|---|---|
| **Red local** (sockets TCP) | UART en el puerto 4000 y HTTP de depuración en el 8080 | `bind`/`connect` fallan o no se puede conectar desde fuera |
| **Ventana y contexto gráfico** (SDL2) | vídeo, consola y panel | `SDL_CreateWindow` falla o la ventana no aparece |
| **Dispositivo de audio** (WASAPI) | SID | avisos de audio y sin sonido (el emulador sigue) |
| **Proceso persistente** | el emulador corre hasta que se cierra | el shell lo mata al terminar la llamada |
| **Escribir junto al .exe** | `SDL2.dll` y `tarjeta.img` | falla la copia o la apertura de la SD |

**Consecuencia para un agente:** si el entorno de ejecución que usas está
sandeado, lanza el emulador con **permisos fuera del sandbox** (unsandboxed),
y a poder ser **desacoplado** del shell. Si no puedes, no sigas intentándolo:
pidiendo una y otra vez el mismo comando solo se pierde tiempo. Las alternativas
son:

1. Pedir al usuario que lo lance (`run_debug.bat`) y trabajar solo con los
   endpoints HTTP, que sí funcionan desde cualquier sitio.
2. Usar `make test`, que **no** necesita SDL ni red (prueba el intérprete de
   terminal).
3. Usar herramientas puras de CPU, como `tools/diag_boot.cpp`, que se compilan
   y ejecutan sin ventana.

Cómo se pide según la herramienta que estés usando:

| Entorno | Cómo |
|---|---|
| Herramientas tipo Zed / Cursor | marcar la llamada al terminal como **unsandboxed** (o "fuera del sandbox") y dar un motivo: *el emulador necesita red local y ventana* |
| Docker | `--network host` (Linux) o publicar los puertos `-p 4000:4000 -p 8080:8080`; en Windows/macOS la ventana SDL2 no se ve dentro del contenedor |
| WSL | funciona, pero la ventana necesita WSLg; los puertos son locales a WSL salvo que los redirijas |
| Contenedor sin interfaz gráfica | compilar con `make` sin SDL: el emulador arranca **sin ventana** y el UART y el HTTP siguen sirviendo |

> El síntoma típico de ESTAR sandeado: el proceso arranca, escribe las primeras
> líneas y muere; o `curl localhost:8080` da *connection refused* aunque el
> proceso exista.

Para lanzarlo a mano (Windows), **desacoplado**:

```powershell
Start-Process -FilePath '.\emulador.exe' `
  -ArgumentList 'rom\monitor.bin','4000','tarjeta.img','--debug=8080' `
  -WorkingDirectory (Get-Location) `
  -RedirectStandardOutput '.tmp\o.log' `
  -RedirectStandardError  '.tmp\e.log'
```

- **Las redirecciones son obligatorias.** Sin `-RedirectStandardOutput`, el
  proceso hereda la consola del lanzador y la salida puede llenar el pipe y
  **bloquear** el emulador.
- `-WorkingDirectory` evita sustos si el lanzador cambia de carpeta: la ROM y
  `tarjeta.img` se buscan relativas a ella.
- `nohup ... &` **no** sirve en Windows: no existe `nohup` real y el proceso
  queda en el árbol del shell, que se lo lleva por delante al terminar la
  llamada. Por eso hay que usar `Start-Process` o `emu_agent.py start`.

### Cargar un programa por el UART

**El UART acepta UNA sola conexión a la vez.** Mientras hay un cliente
conectado, un segundo `connect()` al 4000 no se atiende (queda en la cola del
`listen` y parece "conectar" sin recibir nada). Abre **una** conexión por
sesión, manda todos los comandos por ella y ciérrala al final.

```python
import socket, time

def sesion(comandos):
    """Abre una conexion, manda los comandos y la cierra limpiamente."""
    s = socket.create_connection(('127.0.0.1', 4000), 3)
    try:
        for cmd, espera in comandos:
            s.sendall(cmd.encode() + b'\r')
            time.sleep(espera)
    finally:
        # Cierre ordenado: manda FIN (recv() del emulador devuelve 0).
        try:
            s.shutdown(socket.SHUT_WR)
        except OSError:
            pass
        s.close()

sesion([('load PACMAN.BIN 0800', 2.0), ('r 0800', 3.0)])
```

La **dirección de carga debe coincidir con la de enlace del binario**. Si no,
el programa ejecuta basura y no avisa.

#### Reconectar por comando es un antipatrón

```python
def enviar(cmd):                       # MAL
    s = socket.create_connection(('127.0.0.1', 4000), 3)
    s.sendall(cmd); time.sleep(0.9); s.close()
```

Cada llamada abre y cierra un socket. Si el cierre es abrupto (sin leer y sin
`shutdown`), Windows envía un **RST**. El emulador lo detecta y libera el
cliente desde `639b92b`, pero **seguir reconectando sigue siendo frágil**: cada
conexión nueva reinicia la sesión del terminal y se pierde la salida intermedia.

#### Si el puerto 4000 deja de aceptar conexiones

Síntoma: `connection refused` aunque el emulador esté vivo (el 8080 responde).

```powershell
netstat -ano | findstr :4000     # busca una linea en CLOSE_WAIT
python tools/emu_agent.py stop
python tools/emu_agent.py start
```

El log del emulador dice el motivo al desconectar:

```
Cliente conectado
Cliente desconectado (conexión perdida (error 10054))   <- RST del cliente
Cliente desconectado (el cliente cerró)                 <- FIN limpio
```

El **error 10054** es `WSAECONNRESET`: el cliente cerró sin leer lo pendiente o
se mató el proceso. No es un fallo del emulador, pero indica que el script
debería cerrar con `shutdown(SHUT_WR)`.

---

## 3. Qué puede leer un agente

| Endpoint | Para qué |
|---|---|
| **`POST /run?name=X.BIN&addr=0800`** | **Reinicia, carga y ejecuta en un paso** (cuerpo = binario). Es el equivalente del botón RUN |
| **`/joy?press=left,fire&hold=200`** | **Pulsa el joystick** sin tocar el UART. `release=1` suelta todo |
| **`/btn?press=a,b&hold=200`** | **Pulsa BTN_A/BTN_B** (`$C005`). `release=1` los suelta |
| `/console.txt` | **Lo más útil** para programas de texto: la pantalla de 80×24 en texto plano |
| `/console.png` | Captura de la consola con colores (640×384), `?scale=2..4` |
| `/sdcard/ls` | Archivos de la SD y espacio libre |
| `POST /sdcard/write?name=X.BIN` | Añade un archivo en caliente (cuerpo = datos). Remonta solo |
| `/sdcard/delete?name=X.BIN` | Borra un archivo de la imagen. Remonta solo |
| `/sdcard/rename?name=X.BIN&to=Y.BIN` | Renombra un archivo (conserva los datos). Remonta solo |
| `/sdcard/read?name=X.BIN` | Devuelve los **bytes** del archivo (para verificar lo que generó el ensamblador) |
| `/sdcard/remount` | Fuerza el re-montaje del monitor (`sd` por el UART) |
| `/uart?cmd=TEXTO` | Escribe en el UART como PuTTY (añade Enter). También `?data=` o POST |
| `/screen.png` | Captura del vídeo del FPGA (320×240), `?scale=2..4` |
| `/vram.txt` | Tilemap, atributos y OAM en hexadecimal + vista ASCII 40×30 |
| `/vram.json` | Lo mismo, estructurado |
| `/state.txt` | CPU (PC, registros, flags, ciclos), GPIO (joystick + LEDs), Core de Vídeo, SID, UART |
| `/ram.bin` | RAM cruda (`?start=&len=`) |

### `POST /run`: compilar y probar en una sola llamada

Es la vía corta para un agente que acaba de compilar un binario y quiere verlo
funcionando sin abrir PuTTY ni esperar a mano entre `LOAD` y `R`.

```bash
curl --data-binary @JUEGO.BIN "http://localhost:8080/run?name=JUEGO.BIN&addr=0800"
sleep 2
curl -s http://localhost:8080/screen.png -o pantalla.png
```

Hace, en orden: escribe el binario en la SD y remonta, **reinicia la CPU**,
vacía la FIFO del UART, manda `LOAD <nombre> <addr>` y, 800 ms después, `R`.
Responde en milisegundos (no espera al monitor); el resultado se mira en
`/console.txt` o `/screen.png` entre 1 y 2 s después.

| Parámetro | Por defecto | Nota |
|---|---|---|
| `name` | — | nombre 8.3 en la SD. Sin cuerpo POST, ejecuta uno que ya esté |
| `addr` | `0800` | hexa 4 dígitos, `0000`-`7FFF` |

Sin cuerpo POST también funciona, para relanzar lo que ya está en la tarjeta:

```bash
curl "http://localhost:8080/run?name=TETRIS.BIN"
```

> **Reinicia siempre.** Es lo que permite ejecutar programas uno detrás de
> otro: si hay un juego en marcha, nadie lee el UART y el `LOAD` quedaría en la
> FIFO. Es el mismo efecto que el botón `RESET` de la ventana.
>
> **La dirección importa**: `0800` para los juegos, `2700` para el SID player.
> Cargar en la dirección equivocada no da error; el programa ejecuta basura.

### `/joy`: mover el joystick sin pasar por el UART

El puerto 1 (joystick Atari) se puede manejar por HTTP. Es la vía cómoda para
un agente: no compite con el UART del programa, y el estado del botón dura un
tiempo acotado.

```bash
curl "http://localhost:8080/joy?press=left,fire&hold=200"
curl "http://localhost:8080/joy?release=1"
```

| Parámetro | Valor |
|---|---|
| `press` | `up`, `down`, `left`, `right`, `fire`, `fire2` (alias `b2`, segundo botón: bit 2) (separados por coma). `none` = ninguno |
| `hold` | ms que dura la pulsación (máx. 5000). **Sin `hold`, el botón queda apretado** hasta `release=1` o el siguiente `press` |
| `release` | `1` suelta todos los botones |

La respuesta dice cómo quedó el puerto:

```
OK: joy left,fire durante 200 ms
joy HTTP = $6C (activo en bajo; $FC = sin pulsar)
pulsado: left fire
```

> **Se combina con la ventana.** Si en el emulador hay un mando o el teclado en
> modo `JOY`, la pulsación por HTTP y la de la ventana se **suman**: vale
> cualquiera de las dos. No hay que elegir.
>
> **El programa tiene que leer el joystick.** Si no llamó a `joy_init()` (los
> bits 3-7 de `$C002` a entrada), la respuesta lo avisa con un `AVISO:` y el
> juego no reaccionará. Se comprueba también en `/state.txt` → `dir1`.
>
> **`hold` es una red de seguridad.** Un agente que mande `press=left` y se corte
> a medias dejaría la nave pegada a la izquierda; con `hold` el botón se suelta
> solo.

Con `emu_agent.py`:

```bash
python tools/emu_agent.py joy fire            # 150 ms
python tools/emu_agent.py joy left,fire 800
python tools/emu_agent.py joy release
```

### `/state.txt`: distinguir "calcula" de "colgado"

La sección `CPU:` es lo primero del volcado, porque es lo que se mira al
depurar un programa que parece parado:

```
=== ESTADO DEL EMULADOR ===
CPU:
  PC=80DE  SP=F7  A=01  X=00  Y=FE  SR=24
  flags: --U--I--  (N V - B D I Z C)
  ciclos: 14221182  (4.21 s a 3.375 MHz)
```

- **`PC` que cambia** entre dos lecturas → el programa ejecuta. Si cae dentro de
  una rutina conocida (según el `.map` del build), está calculando, no colgado.
- **`PC` clavado** en la misma dirección → bucle cerrado o espera. Si es un
  bucle de teclado, es normal; si no, está atascado.
- **`SP` que baja sin volver** → desbordamiento de pila. En reposo suele rondar
  `F5`-`FD`. Es la pila del 6502; la de cc65 del monitor es otra: su puntero
  está en `$0E-$0F` y ocupa `$0780-$07FF` (monitor v3.0.0 y posteriores). Si baja de `$0780`,
  se ha desbordado.
- **`ciclos`** sirve para medir cuánto tarda una rutina sin instrumentarla:
  lee antes y después y resta.

### Ejemplos

```bash
curl http://localhost:8080/console.txt
curl -o ojo.png "http://localhost:8080/screen.png?scale=2"
curl http://localhost:8080/state.txt | head -40

# Inyectar un binario sin reiniciar el emulador (remonta solo):
curl --data-binary @JUEGO.BIN "http://localhost:8080/sdcard/write?name=JUEGO.BIN"
curl "http://localhost:8080/sdcard/ls"

# Compilar y probar en un paso (reinicia, carga y ejecuta):
curl --data-binary @JUEGO.BIN "http://localhost:8080/run?name=JUEGO.BIN&addr=0800"

# Jugar sin teclado ni mando: pulsar izquierda + disparo 200 ms
curl "http://localhost:8080/joy?press=left,fire&hold=200"
curl "http://localhost:8080/joy?release=1"
curl "http://localhost:8080/sdcard/rename?name=JUEGO.BIN&to=JUEGO2.BIN"
curl "http://localhost:8080/sdcard/delete?name=JUEGO2.BIN"

# Forzar el re-montaje (tras tocar la imagen por fuera):
curl "http://localhost:8080/sdcard/remount"

# Teclear en el monitor sin PuTTY (con ?cmd= se añade el Enter):
curl "http://localhost:8080/uart?cmd=help"
curl "http://localhost:8080/console.txt"    # leer la respuesta
```

`write`, `delete` y `rename` **remontan solos** el directorio del monitor para
que lo vea al instante. Añade `&remount=0` si vas a hacer varias operaciones
seguidas y prefieres remontar una sola vez al final con `/sdcard/remount`.

> **El monitor cachea el directorio**: `/sdcard/ls` siempre muestra la imagen
> real, pero el firmware 6502 (`LS`, `LOAD`, `d`) sigue viendo la lista vieja
> hasta que se re-monta. La ventana re-monta sola cuando es ella la que añade,
> borra o renombra.

> **El emulador debe ejecutarse FUERA de un sandbox**: abre ventana (SDL2) y
> escucha en red (4000/8080). Dentro de un sandbox no funciona; lánzalo en el
> shell normal del usuario.

Sobre `/uart`: es **asíncrono**. La respuesta trae solo «OK: N bytes al UART»;
no espera a que el monitor conteste. Para leer el resultado, haz una pausa
de un par de décimas y consulta `/console.txt`:

```bash
curl -s "http://localhost:8080/uart?cmd=ls" >/dev/null
sleep 0.5
curl -s "http://localhost:8080/console.txt" | tail -20
```

Usa `?cmd=` (añade Enter) casi siempre; `?data=` es para mandar pulsaciones
sueltas o texto sin ejecutar. El Enter del monitor es `\r` (`%0D`), no `\n`.
`?cmd=` **vacío devuelve 400 y no envía nada**: un Enter suelto hace que el
monitor responda `ERR:` y ensucia la consola.

`/state.txt` incluye también el **flag de usuario** (`$C004 flag usuario: 0/1`),
un bit R/W que sobrevive al reset del sistema y sirve para que el software
recuerde estado entre reinicios.

`/state.txt` incluye la tabla de pines del puerto 1 (bit, pin del FPGA, señal,
modo entrada/salida y nivel), que es lo que hace falta para depurar el joystick:
si los bits 3-7 no están en `entrada`, el programa no llamó a `joy_init()`.

---

## 4. Comprobar que el programa corre

1. `/state.txt` → mira `PC`. Si no se mueve entre dos lecturas, el programa está
   colgado (bucle sin retorno, esperando una IRQ que no llega, o `JMP` a un
   vector que no existe).
2. Si `PC` avanza pero no se ve nada: mira la **superficie correcta** (tabla del
   punto 1) y luego:
   - vídeo: `/vram.txt`, campo `tiles escritos`;
   - consola: `/console.txt`, puede estar limpia porque el programa no ha
     escrito nada o ha hecho `ESC[2J`.
3. Si hay basura en la consola: mira si el programa emite secuencias ANSI no
   soportadas o bytes en otra codificación (este sistema usa **CP437**, no
   UTF-8).

---

## 5. Trampas conocidas

| Trampa | Qué pasa | Qué hacer |
|---|---|---|
| Lanzar con `(... &)` desde un shell | el proceso muere al cerrar el shell; **no es un fallo del emulador** | lanzar desacoplado (`Start-Process`, `setsid`, `emu_agent.py start`) |
| **Lanzar dentro de un sandbox** | no hay red ni ventana: el emulador no arranca o no responde | ejecutarlo **fuera del sandbox** (ver §2) |
| `emulador.exe` en ejecución | `make` falla con *Permission denied* al enlazar | cerrar el emulador antes de compilar |
| Dos instancias abiertas | la segunda no abre el puerto 4000 y `connection refused` | comprobar con `tasklist` y cerrar las sobrantes |
| Esperar salida antes de cargar | el monitor ya escribió su banner al arrancar | el banner se pierde si conectas tarde; usa `/console.txt` para el estado actual |
| Capturar demasiado pronto | el programa aún está cargando | esperar ~2 s tras `load` y ~3 s tras `r` |
| Creer que el ANSI no llega | el texto sí llega; el que interpreta es el host | este emulador **sí** interpreta ANSI (CUP, ED, EL, SGR) y CP437 |
| Buscar Unicode | el cable mueve bytes sueltos | el panel lo dibuja, pero no lo cuentes para el programa |
| Espacios sin codificar en `?cmd=` | `curl` sale con **código 3** y no envía nada | codificarlos como `%20` |
| Recompilar sin mirar antes | trabajo duplicado y se pisa el `.exe` del usuario | si `emulador.exe` existe, **ejecutar**; compilar solo si falta o lo piden |
| Suponer qué se cargó | se depura código que no es el que corre | leer `bytes en` en `/console.txt` y compararlo con el `.bin` |

### Un comando, un ciclo

Reiniciar, cargar, ejecutar y capturar son **un solo paso**, no cuatro
decisiones. Separarlos multiplica la espera por cada ida y vuelta:

```bash
python tools/emu_agent.py stop  >/dev/null 2>&1; sleep 1
python tools/emu_agent.py start >/dev/null 2>&1; sleep 4
curl -s "http://localhost:8080/uart?cmd=LOAD%20PACMAN.BIN%200800" >/dev/null; sleep 2
curl -s "http://localhost:8080/uart?cmd=R%200800" >/dev/null; sleep 3
curl -s -o captura.png http://localhost:8080/screen.png
curl -s http://localhost:8080/console.txt | grep "bytes en"
```

### Cuando "sigue viéndose igual"

Antes de tocar código, en este orden y parando en el primero que falle:

| Comprobación | Cómo | Esperado |
|---|---|---|
| ¿El emulador responde? | `emu_agent.py status` | HTTP contesta |
| ¿Qué cargó? | `/console.txt` → `bytes en` | = tamaño del `.bin` |
| ¿Qué hay en la tarjeta? | `/sdcard/ls` y `/sdcard/read?name=X` | = tamaño del `.bin` |
| ¿Está en el prompt? | `/console.txt` | empieza por `>` |

Si el tamaño que reporta el monitor no coincide con el binario, el problema es
la tarjeta o el nombre del fichero: **no es el código**.

---

## 6. Qué NO hace el emulador

- **No** valida la codificación: el UART mueve bytes sueltos, como el hardware.
  El panel **entiende** UTF-8 para poder dibujar símbolos modernos (fichas de
  ajedrez, flechas) en **una sola celda**, pero eso es solo de presentación.
- La consola es de **solo lectura hacia la emulación**: solo refleja lo que la
  CPU transmitió. El teclado del PC sí puede escribir en el programa, pero solo
  si el selector del panel está en `UART` (por defecto); en `JOY` mueve el
  joystick. Lo que entra va por `Uart::enqueue_rx`, el mismo camino que el socket
  4000 o `/uart?cmd=`.
- El ANSI cubierto es el habitual de consola: no hay regiones de scroll,
  ratón ni consultas de estado del cursor.
- La consola es **80×24 fija** (con scrollback interno), no redimensionable por
  el programa.
- Los sprites **no** se pintan en orden: en cada píxel gana el **opaco de menor
  índice** de OAM y a través de su color 0 se ve el siguiente. Caben **12 por línea**;
  del 13º en adelante no se dibujan. `OVERFLOW` se activa al llegar a 12 y en VBLANK
  solo informa de la línea 239. Detalle en `GUIA-USO.md` §9 «Sprites».

---

## 6b. VRAM: estado inicial

Lo que el emulador deja en la VRAM al arrancar **no es todo cero**. Si tu arte se
ve bien aquí y mal en la placa, mira primero esto.

| Zona | Tras el arranque |
|---|---|
| Tilemap | `$20` (espacio); tras un setup, a cero |
| Atributos | a cero |
| Patrones de **fondo** 0–7 | 8 tiles de demo |
| Patrones de **fondo** `$20`–`$7F` | **fuente ASCII** |
| Patrones de **sprite 0–2** | formas de demo: cara, rombo y X |
| Patrones de **sprite 3–63** | a cero |

Un setup (`$D816`) limpia tilemap, atributos, fondo 0–7 y sprite 0–2, y
reexpande la fuente.

> **Los patrones 0–2 no están reservados.** Los 64 (0–63) son utilizables; solo
> hay que **escribirlos** en vez de asumir que arrancan vacíos. Igual pasa con
> los **tiles de fondo 0–7**.
>
> ⚠️ **El setup BORRA ese arte**: recorre esas mismas fases escribiendo ceros, así
> que deja a cero los tiles de fondo 0–7 y los patrones de sprite 0–2. Recárgalos
> después del setup si los usas.
>
> **Espera `VIDEO_READY`** (bit 4 de `$D803`) antes de escribir: durante el
> arranque y mientras dure un setup `$D816` el core **ignora** las escrituras del
> CPU a la VRAM.

El color del trazo de la fuente lo elige `$D818` (0–3): 0 = invisible, 1, 2 y 3
(el blanco por defecto, 3). **Escribirlo no repinta**: hay que disparar SETUP
(`$D816`) para reexpandir la fuente — y ese SETUP borra la VRAM, así que es algo
para fijar al arrancar, no en caliente.

> La **cara** que se ve arriba a la izquierda al arrancar viene de ahí: el OAM
> empieza a cero y el sprite 0 queda en (0,0) con el patrón 0. En un monitor
> real puede quedar recortada por overscan (fila 0). No es un fallo del
> emulador.

El puntero de paleta (`$D813`/`$D815`) **satura en 31**: tras escribir la
entrada 31 se queda ahí, no vuelve a 0. Para reiniciar hay que recargar `$D813`.

---

## 7. Formatos de la consola

- `/console.txt`: **24 líneas de 80 bytes + `\n` cada una, siempre en CP437**.
  Un byte por celda, sin convertir a UTF-8 y **sin depender del modo del panel**:
  la misma pantalla da exactamente el mismo fichero en CP437 y en UTF-8. Es lo
  que hay que usar para comparar byte a byte.
- `/console.png`: 640×384 píxeles (celda 8×16), colores ANSI de 16 colores,
  fondo negro. Mismo resultado que ver la ventana, y **esto sí** depende del
  modo: con UTF-8 se usan glifos Unicode (fichas de ajedrez, flechas).

Para comparar con lo que ve un humano por PuTTY: si el programa usa CP437, PuTTY
debe estar en modo DOS (CP437); si usa UTF-8 (fichas de ajedrez, por ejemplo),
PuTTY debe estar en UTF-8. En el emulador el modo del panel solo afecta al
dibujo: con `UTF-8` se ve lo mismo que en un PuTTY en UTF-8. Ver
[`PUTTY-SETUP.md`](PUTTY-SETUP.md).

---

## 8. Pruebas sin abrir la ventana

```bash
make test                       # todas las pruebas (para en la primera que falla)
./test_terminal.exe ROM.bin     # además interpreta un binario
```

| Prueba | Qué cubre |
|---|---|
| `test_terminal` | intérprete ANSI/CP437 de la consola |
| `test_gpio_flag` | GPIO y el flag de autoarranque `$C004`/`$C005` |
| `test_video` | core de vídeo: paletas (8+8, `PAL_PTR` de 6 bits), patrones de demo, **512 tiles (banco de tiles) y 256 patrones de sprite**, flips y PRIO de celda, SOLID_HIT, scroll, bandas, **tabla por línea**, line buffer (**16 por línea**) |
| `test_sd_nombre` | recorte de nombres a 8.3 al añadir archivos |
| `test_tcp_puerto` | puerto TCP ocupado |
| `test_run` | nombres para `POST /run` |
| `test_perif` | CPU, RAM de 32 KB, **OAM sombra**, **IRQ de vídeo, colisión sprite↔sprite, mul/div y fundido**, SD (FAT, tarjeta llena, SDHC), timer, UART... |

Útil para comprobar cambios en el emulador sin lanzar la ventana ni el
emulador completo. El enlace de `emulador.exe` falla si el emulador está
abierto; las pruebas no lo necesitan.
