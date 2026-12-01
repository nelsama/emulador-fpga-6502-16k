#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class Bus;

// Servidor HTTP para observar el emulador desde fuera: una IA, un navegador o
// un script pueden pedir la pantalla, la VRAM, el estado y la RAM sin detener
// la emulación. Es la vía de depuración del software que se ejecuta en la
// máquina emulada.
//
//   GET /                 índice con vista previa en vivo y estado
//   GET /screen.png       captura exacta de lo que saldría por HDMI
//                         (&scale=1..4 para ampliar)
//   GET /screen.ppm       la misma imagen sin comprimir
//   GET /vram.txt         tilemap + atributos + OAM en texto
//   GET /vram.json        tilemap + atributos + OAM en JSON
//   GET /state.txt        CPU, LEDs, SID, estado del vídeo
//   GET /ram.bin         32 KB de RAM (&start=&len= para trozos)
//
// Arranca SIEMPRE con el emulador en el puerto 8080. Para cambiarlo:
//   emulador.exe rom.bin 4000 tarjeta.img --debug-http=8081
// o la variable de entorno EMU_DEBUG_PORT. Con 0 se desactiva.
//
// Las conexiones se atienden de forma incremental en poll(): generar y enviar
// una captura grande (230 KB) nunca bloquea el bucle de emulación.
class DebugServer {
public:
  DebugServer();
  ~DebugServer();

  bool start(int port, Bus& bus);
  void stop();
  void poll();

  int port() const { return port_; }
  bool active() const { return listen_ != kInvalid || listen6_ != kInvalid; }

  // Tarjeta SD para los endpoints /sdcard/*. nullptr = sin tarjeta montada.
  void set_sdcard(class SdCardImpl* sd) { sd_ = sd; }

  // CPU para incluir PC/registros en /state.txt. nullptr = sin datos de CPU.
  void set_cpu(class Cpu6502* cpu) { cpu_ = cpu; }

  // Comandos que hay que inyectar al UART más adelante, con su instante.
  //
  // El `/run` necesita mandar `LOAD` y luego `R` separados en el tiempo: el
  // monitor tarda en arrancar (~0,3 s), en releer el directorio si se acaba de
  // escribir un archivo, y en leer el binario por SPI. Enviarlos de golpe hacía
  // que el `R` se perdiera o que el LOAD no encontrara el archivo.
  // `main.cpp` los inyecta cuando vence cada plazo.
  struct ComandoDiferido {
    long long cuando;
    std::string cmd;
  };
  void programar_comando(long long cuando, std::string cmd);
  void cancelar_comandos() { diferidos_.clear(); }
  bool hay_comandos_pendientes() const { return !diferidos_.empty(); }
  // Saca el primero cuyo plazo ya venció. Devuelve false si no hay ninguno.
  bool tomar_comando_vencido(long long ahora, std::string* cmd);

  // --- Joystick por HTTP ($C000, puerto 1) --------------------------------
  //
  // `GET/POST /joy?press=left,fire&hold=200` aprieta y suelta botones sin
  // abrir PuTTY. El formato es el del puerto 1 (activo en bajo): aquí se expone
  // con nombres para no tener que manejar máscaras desde un script.
  //
  // El estado vive aquí y NO se pisa: la ventana recibe el suyo por su lado y
  // main.cpp combina los dos (una pulsación de cualquiera de los dos vale).
  // Estado actual de los bits del joystick, con la lógica del puerto 1.
  uint8_t joy_http() const { return joy_bits_; }
  // Aplica una pulsación con duración: pasado `hasta` (ms) se suelta sola, para
  // que un agente que se cae a medias no deje el botón apretado para siempre.
  void pulsar_joy(uint8_t bits, long long hasta_ms) {
    joy_bits_ = (uint8_t)(joy_bits_ & (uint8_t)~bits);  // 0 = pulsado
    joy_soltar_ = hasta_ms;
  }
  void soltar_joy() {
    joy_bits_ = 0xFC;  // Gpio::JOY_IDLE (bits 2-7 sueltos)
    joy_soltar_ = 0;
  }
  // Suelta las pulsaciones cuyo plazo venció. Lo llama el bucle principal.
  void tick_joy(long long ahora_ms) {
    if (joy_soltar_ && ahora_ms >= joy_soltar_) soltar_joy();
    if (btn_soltar_ && ahora_ms >= btn_soltar_) soltar_botones();
  }

  // Pulsadores de $C005 por HTTP (`/btn?press=a,b&hold=200`), activos en bajo.
  uint8_t botones_http() const { return btn_bits_; }
  void pulsar_botones(uint8_t bits, long long hasta_ms) {
    btn_bits_ = (uint8_t)(btn_bits_ & (uint8_t)~bits);
    btn_soltar_ = hasta_ms;
  }
  void soltar_botones() {
    btn_bits_ = 0x03;
    btn_soltar_ = 0;
  }

private:
  struct Conn;
  struct Response {
    std::string status;
    std::string type;
    std::string body;
    // Cabeceras adicionales ya formateadas (cada una con su \r\n). Las usa
    // /sdcard/read para devolver X-File-Name y X-File-Size.
    std::string extra_headers;
  };

  bool step(Conn& c);
  void build_response(Conn& c, const std::string& head);
  std::string index_html() const;

  static long long now_ms();
public:
  // Milisegundos desde el arranque del sistema (GetTickCount). Es la base en
  // que se expresan los plazos de los comandos diferidos; main.cpp lo usa para
  // saber cuándo hay que inyectarlos.
  static long long ms_ahora() { return now_ms(); }

private:

  static constexpr long long kInvalid = -1;
  long long listen_ = kInvalid;  // socket de escucha IPv4 (127.0.0.1)
  long long listen6_ = kInvalid; // socket de escucha IPv6 (::1)
  int port_ = 0;
  Bus* bus_ = nullptr;
  class SdCardImpl* sd_ = nullptr;
  class Cpu6502* cpu_ = nullptr;
  // Cuerpo de la petición en curso (POST). Vacío en GET.
  std::string cuerpo_peticion_;
  Response resp_;
  std::vector<std::unique_ptr<Conn>> conns_;
  std::vector<ComandoDiferido> diferidos_;  // ver programar_comando()
  uint8_t joy_bits_ = 0xFC;   // = Gpio::JOY_IDLE: puerto 1 vía HTTP (activo en bajo)
  uint8_t btn_bits_ = 0x03;   // $C005 vía HTTP (activo en bajo)
  long long btn_soltar_ = 0;
  long long joy_soltar_ = 0;  // instante en que se sueltan las pulsaciones
};
