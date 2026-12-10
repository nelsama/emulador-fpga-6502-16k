// Pruebas de CPU, timer, UART, SD y reset de la placa contra el RTL.
//
// La CPU se compara a fondo con el VHDL en tools/cosim_cpu (make cosim); aquí quedan
// los casos que no necesitan GHDL.
#include <cstdio>
#include <string>
#include <vector>

#include "bus.h"
#include "cpu_6502.h"
#include "gpio_uart.h"
#include "psram_bank.h"
#include "ram_rom.h"
#include "sd_card.h"
#include "sid.h"
#include "spi_sd.h"
#include "timer.h"
#include "uart.h"
#include "video/video.h"

static int fallos = 0;
static void check(bool ok, const char* que) {
  if (ok) return;
  std::printf("  FALLO: %s\n", que);
  fallos++;
}

struct Maquina {
  Bus bus;
  Cpu6502 cpu{bus};
  explicit Maquina(const std::vector<uint8_t>& prog) {
    std::vector<uint8_t> rom(16384, 0xEA);
    rom[0x3FFC] = 0x00; rom[0x3FFD] = 0x02; // RESET -> $0200
    rom[0x3FFE] = 0x00; rom[0x3FFF] = 0x10; // IRQ   -> $1000
    bus.ram_rom()->load_rom(rom.data(), rom.size());
    for (size_t i = 0; i < prog.size(); i++) m((int)(0x200 + i)) = prog[i];
    cpu.reset();
  }
  uint8_t& m(int a) { return bus.ram_rom()->ram()[a]; }
  int run(int n) {
    int t = 0;
    while (n--) {
      cpu.step();
      t += cpu.last_cycles();
      bus.tick((uint32_t)cpu.last_cycles());
    }
    return t;
  }
};

static void test_cpu() {
  { // LDA (zp,X)
    Maquina k({0xA2, 4, 0xA1, 0x10});
    k.m(0x14) = 0; k.m(0x15) = 3; k.m(0x300) = 0x77;
    k.run(2);
    check(k.cpu.a() == 0x77, "cpu: (zp,X) suma X antes de leer el puntero");
  }
  { // ASL abs,X
    Maquina k({0xA2, 1, 0x1E, 0x00, 0x03});
    k.m(0x301) = 1; k.m(1) = 0x40;
    k.run(2);
    check(k.m(0x301) == 2 && k.m(1) == 0x40, "cpu: ASL abs,X no recorta la direccion");
  }
  { // decimal
    Maquina k({0xF8, 0x18, 0xA9, 0x19, 0x69, 0x01, 0x38, 0xE9, 0x05});
    k.run(4);
    check(k.cpu.a() == 0x20, "cpu: ADC decimal");
    k.run(2);
    check(k.cpu.a() == 0x15, "cpu: SBC decimal");
  }
  { // ciclos
    Maquina k({0xA2, 0, 0xCA, 0xD0, 0xFD});
    check(k.run(1 + 512) == 2 + 256 * 2 + 255 * 3 + 2, "cpu: ciclos de rama tomada");
    Maquina j({0xA2, 1, 0xBD, 0xFF, 0x03});
    check(j.run(2) == 2 + 5, "cpu: ciclo extra por cruce de pagina");
  }
  { // JAM: parada hasta el reset
    Maquina k({0x02});
    k.run(5);
    check(k.cpu.parada() && k.cpu.pc() == 0x200, "cpu: JAM la detiene");
    k.cpu.reset();
    check(!k.cpu.parada(), "cpu: el reset la recupera");
  }
}

static void test_timer_irq() {
  bool r;
  { // expira tras valor+1 pulsos de 6,75 MHz
    Timer t;
    t.write(0xC034, 0xE8, r); t.write(0xC035, 3, r); // 1000
    t.write(0xC036, 1, r);
    t.tick(500);
    check(!(t.read(0xC036, r) & 0x80), "timer: aun no en 1000 pulsos");
    t.tick(1);
    check((t.read(0xC036, r) & 0x89) == 0x88, "timer: ZERO+IRQ_FLAG y EN se apaga");
    t.write(0xC036, 0x08, r);
    check((t.read(0xC036, r) & 0x88) == 0x80, "timer: escribir bit 3 borra solo IRQ_FLAG");
    t.write(0xC036, 0x80, r);
    check(!(t.read(0xC036, r) & 0x80), "timer: escribir bit 7 borra ZERO");
  }
  { // recarga y prescaler
    Timer t;
    t.write(0xC034, 9, r); t.write(0xC037, 3, r); // 10 cuentas de 4 pulsos = 40
    t.write(0xC036, 0x05, r);
    int veces = 0;
    for (int i = 0; i < 100; i++) { // 200 pulsos
      t.tick(1);
      if (t.read(0xC036, r) & 8) { veces++; t.write(0xC036, 0x0D, r); }
    }
    check(veces == 5, "timer: REPEAT recarga y el prescaler divide");
  }
  { // llega a la CPU como IRQ, con B=0 en la pila
    Maquina k({0x58, 0xEA, 0xEA, 0xEA, 0xEA, 0xEA, 0xEA, 0xEA, 0xEA, 0xEA});
    k.m(0x1000) = 0x40; // RTI
    k.bus.write(0xC034, 4);
    k.bus.write(0xC036, 0x03);
    bool entro = false;
    for (int i = 0; i < 9 && !entro; i++) { k.run(1); entro = k.cpu.pc() == 0x1000; }
    check(entro, "timer: la IRQ llega a la CPU");
    check((k.m(0x100 + (uint8_t)(k.cpu.sp() + 1)) & 0x30) == 0x20, "irq: apila B=0");
  }
  { // CLI surte efecto una instruccion despues
    Maquina k({0x58, 0xE8, 0xE8});
    k.bus.write(0xC036, 0x03); // valor 0: expira enseguida
    k.bus.tick(4);
    k.run(1);                  // CLI
    k.run(1);                  // INX aun se ejecuta
    check(k.cpu.x() == 1, "irq: tras CLI se ejecuta una instruccion mas");
    k.run(1);
    check(k.cpu.pc() == 0x1000, "irq: y despues se atiende");
  }
}

static void test_uart() {
  bool r;
  Uart u;
  u.write(0xC020, 'A', r);
  check((u.read(0xC021, r) & 0x05) == 0x04, "uart: ocupado durante la trama");
  u.tick(289);
  check(!(u.read(0xC021, r) & 1), "uart: 289 ciclos no bastan");
  u.tick(1);
  check((u.read(0xC021, r) & 0x05) == 0x01, "uart: listo a los 290 ciclos (87 us)");
  check(!u.irq(), "uart: sin IRQ si no se habilita");
  u.write(0xC021, 0x01, r);
  check(u.irq(), "uart: IRQ de TX con TX_READY");
  u.write(0xC021, 0x00, r);
  // Recepción: un byte cada 290 ciclos si la CPU los va leyendo.
  for (int i = 0; i < 5; i++) u.enqueue_rx((uint8_t)('0' + i));
  std::string leido;
  for (int c = 0; c < 290 * 6; c += 10) {
    u.tick(10);
    if (u.read(0xC021, r) & 2) leido.push_back((char)u.read(0xC020, r));
  }
  check(leido == "01234", "uart: recibe a la velocidad del cable");
}

static void test_sd() {
  const char* img = "test_perif.img";
  std::remove(img);
  std::string err;
  {
    SdCardImpl sd;
    check(sd.open(img, 1), "sd: crea la imagen");
    // Mas de 64 KB si (PLOAD del monitor v3.7.0 los lleva a la PSRAM), mas
    // de 4 MB no.
    check(!sd.agregar_archivo("G.BIN", std::vector<uint8_t>((4u << 20) + 1), &err),
          "sd: rechaza mas de 4 MB");
    check(sd.agregar_archivo("G.BIN", std::vector<uint8_t>(70000, 7), &err) &&
          sd.borrar_archivo("G.BIN", &err), "sd: acepta 70000 bytes");
    check(sd.agregar_archivo("A.BIN", std::vector<uint8_t>(3000, 1), &err), "sd: agrega");
    const uint32_t libre = sd.espacio_libre();
    // 2900 bytes ocupan los mismos clusters que 3000 (open(img, 1) crea el
    // minimo, una FAT16 de 4 MB con clusters de 512 bytes).
    check(sd.agregar_archivo("A.BIN", std::vector<uint8_t>(2900, 2), &err), "sd: sustituye");
    check(sd.espacio_libre() == libre, "sd: sustituir reutiliza el sitio");
    // Llenar la tarjeta y comprobar que un fallo no borra el original.
    char nombre[16];
    int n = 0;
    for (; n < 200; n++) {
      std::snprintf(nombre, sizeof nombre, "F%d.BIN", n);
      if (!sd.agregar_archivo(nombre, std::vector<uint8_t>(65535), &err)) break;
    }
    check(n > 0 && n < 200, "sd: la tarjeta se llena");
    for (int i = 0; i < 200; i++) {            // y el hueco que queda
      std::snprintf(nombre, sizeof nombre, "R%d.BIN", i);
      if (!sd.agregar_archivo(nombre, std::vector<uint8_t>(512), &err)) break;
    }
    sd.borrar_archivo("F0.BIN"); // FAT: borrar libera los clusters
    check(sd.agregar_archivo("F0.BIN", std::vector<uint8_t>(65535), &err),
          "sd: borrar libera sitio");
    check(!sd.agregar_archivo("A.BIN", std::vector<uint8_t>(65535), &err), "sd: no cabe");
    std::vector<uint8_t> d;
    check(sd.leer_archivo("A.BIN", &d) && d.size() == 2900 && d[0] == 2,
          "sd: si no cabe, el archivo anterior sigue");
    // OCR: CCS depende de HCS.
    auto cmd = [&](uint8_t n, uint32_t arg) {
      sd.transfer((uint8_t)(0x40 | n));
      for (int s = 24; s >= 0; s -= 8) sd.transfer((uint8_t)(arg >> s));
      sd.transfer(0xFF);
      return sd.transfer(0xFF);
    };
    cmd(0, 0); cmd(55, 0); cmd(41, 0); cmd(58, 0);
    check(sd.transfer(0xFF) == 0x80, "sd: sin HCS no se declara SDHC");
    sd.deselect();
    cmd(0, 0); cmd(55, 0); cmd(41, 0x40000000); cmd(58, 0);
    check(sd.transfer(0xFF) == 0xC0, "sd: con HCS es SDHC");
  }
  // Cerrar no reescribe la imagen: un cambio externo sobrevive.
  {
    SdCardImpl sd;
    sd.open(img, 1);
    FILE* f = std::fopen(img, "r+b");
    std::fseek(f, 1000 * 512, SEEK_SET);
    std::fputc(0x5A, f);
    std::fclose(f);
  }
  FILE* f = std::fopen(img, "rb");
  std::fseek(f, 1000 * 512, SEEK_SET);
  check(std::fgetc(f) == 0x5A, "sd: al cerrar no pisa cambios externos");
  std::fclose(f);
  // Un archivo cualquiera no se reformatea.
  f = std::fopen(img, "wb");
  std::fputs("no soy una tarjeta", f);
  std::fclose(f);
  {
    SdCardImpl sd;
    check(!sd.open(img, 1), "sd: rechaza un archivo que no es imagen");
  }
  f = std::fopen(img, "rb");
  std::fseek(f, 0, SEEK_END);
  check(std::ftell(f) == 18, "sd: y no lo toca");
  std::fclose(f);
  std::remove(img);
}

static void test_ram() {
  Maquina k({0xEA});
  Bus& b = k.bus;
  for (int a : {0x3FFF, 0x4000, 0x7FFF}) {
    check(b.read((uint16_t)a) == 0, "ram: arranca a 0");
    b.write((uint16_t)a, (uint8_t)(a >> 8 ^ 0x5A));
  }
  check(b.read(0x3FFF) == 0x65 && b.read(0x4000) == 0x1A && b.read(0x7FFF) == 0x25,
        "ram: 32 KB sin solaparse");
  b.reset_placa();
  check(b.read(0x7FFF) == 0x25, "ram: el reset no la borra");
  b.write(0x8000, 0x12);
  check(b.read(0x8000) == 0xEA, "ram: $8000 sigue siendo ROM");
}

static void test_spi() {
  bool r;
  SpiSd s;
  auto st = [&] { return s.read(0xC042, r); };
  check(st() == 0x30, "spi: en reposo TRDY y TMT");
  s.write(0xC041, 0xAA, r);
  check(!(st() & 0x20), "spi: TRDY a 0 con un byte en cola");
  s.tick(2); // 4 pulsos: cnt pasa por 1, 2, 3 y carga
  check((st() & 0x30) == 0x20, "spi: tras la carga la cola queda libre y TMT a 0");
  s.tick(8);
  check(!(st() & 0x40), "spi: a los 10 ciclos aun no hay byte");
  s.tick(1);
  check(st() & 0x40, "spi: RRDY a los 11 ciclos");
  check(s.read(0xC040, r) == 0xFF && !(st() & 0x40), "spi: leer RX borra RRDY (MISO a 1)");
  check(s.read(0xC041, r) == 0xAA, "spi: TX se puede releer");
  s.tick(10);
  s.write(0xC041, 1, r); s.tick(20); s.write(0xC041, 2, r); s.tick(20);
  check((st() & 0xC4) == 0xC4, "spi: ROE si no se lee a tiempo");
  s.write(0xC041, 3, r); s.write(0xC041, 4, r);
  check((st() & 0x88) == 0x88, "spi: TOE al escribir con la cola llena");
  s.tick(40); s.read(0xC040, r);
  check((st() & 0x0C) == 0x0C, "spi: ROE y TOE no se borran solos");
  s.write(0xC043, 0xFF, r);
  check(s.read(0xC043, r) == 0x0F && s.read(0xC046, r) == 0, "spi: CONTROL de 4 bits");
  s.reset();
  check(st() == 0x30, "spi: el reset borra los errores");
}

static void test_reset_placa() {
  Maquina k({0xEA});
  Bus& b = k.bus;
  check(b.read(0xC002) == 0xFF, "gpio: los puertos arrancan como entrada");
  b.write(0xC002, 0); b.write(0xC004, 1); b.write(0xD804, 99); b.write(0xC036, 3);
  b.write(0xD800, 0); b.write(0xD801, 0xC0); b.write(0xD802, 77); // OAM
  b.reset_placa();
  check(b.read(0xC002) == 0xFF && b.read(0xC036) == 0, "reset: GPIO y timer");
  check(b.read(0xC004) == 1, "reset: conserva el flag de usuario");
  check(b.video()->scroll().x == 0, "reset: scroll a 0");
  check(!(b.read(0xD803) & 0x10), "reset: VIDEO_READY a 0 durante el init");
  b.tick(700);
  check((b.read(0xD803) & 0x10) && b.video()->tilemap()[0] == 0x20, "reset: init de arranque");
  check(b.video()->oam()[0] == 77, "reset: conserva el OAM");
  check(b.video()->sprite_patterns()[0] == 0x3C, "reset: arte de demo");
}

static void test_sid_muestras() {
  Sid s;
  std::vector<int16_t> o;
  size_t n = 0;
  for (int i = 0; i < 2000; i++) { s.tick(3375); s.sacar_audio(o); n += o.size(); }
  check(n > 95950 && n < 96050, "sid: 48000 muestras/s (reSIDfp redondea +-0,05 %)");
}

// OAM sombra ($D900-$D9EF) y copia en el VBLANK ($D81D), como video_bus.vhd +
// video_core.vhd: la sombra se lee, la copia espera al PRINCIPIO del próximo
// VBLANK (el frame en curso no cambia) y pisa lo escrito por el puerto.
static void test_oam_sombra() {
  Maquina k({0xEA});
  Bus& b = k.bus;
  Video* v = b.video();
  for (int n = 0; n < 200 && !(b.read(0xD803) & 0x10); n++) b.tick(10);   // init
  b.write(0xD801, 0xC0);
  for (int i = 0; i < 160; i++) { b.write(0xD800, (uint8_t)i); b.write(0xD802, 0x11); }
  for (int i = 0; i < 160; i++) b.write((uint16_t)(0xD900 + i), (uint8_t)(i ^ 0x5A));
  check(b.read(0xD900) == 0x5A && b.read(0xD99F) == (0x9F ^ 0x5A), "sombra: se lee lo escrito");
  check(b.read(0xD9F0) == 0xFF, "sombra: $D9F0 fuera (bus abierto)");
  check(v->oam()[0] == 0x11 && v->oam()[159] == 0x11, "sombra: sin $D81D no toca la OAM");
  // Pedir la copia en la zona visible: espera al VBLANK
  while (b.read(0xD803) & 0x80) b.tick(1);
  for (int n = 0; n < 100; n++) b.tick(1);
  b.write(0xD81D, 0);
  check(v->oam_commit_pending(), "sombra: $D81D deja la copia pendiente");
  while (!(b.read(0xD803) & 0x80)) {
    if (v->oam()[0] != 0x11) break;
    b.tick(1);
  }
  check(b.read(0xD803) & 0x80, "sombra: la OAM no cambia antes del VBLANK");
  bool igual = true;
  for (int i = 0; i < 160; i++)
    if (v->oam()[i] != (uint8_t)(i ^ 0x5A)) igual = false;
  check(igual && !v->oam_commit_pending(), "sombra: al empezar el VBLANK la OAM es la sombra");
  // Por el puerto despues de la copia: vale hasta la siguiente copia
  b.write(0xD800, 0); b.write(0xD801, 0xC0); b.write(0xD802, 0x33);
  for (int n = 0; n < 2000; n++) b.tick(10);
  check(v->oam()[0] == 0x33, "sombra: sin otra $D81D el puerto se conserva");
  b.write(0xD81D, 0);
  for (int n = 0; n < 6000; n++) b.tick(10);   // > 1 frame (56.306 ciclos)
  check(v->oam()[0] == 0x5A, "sombra: la siguiente copia pisa lo del puerto");
}

// Fase 23: multiplicador/divisor, colisión sprite<->sprite e IRQ de vídeo.
static void test_fase23() {
  Maquina k({0xEA});
  Bus& b = k.bus;
  Video* v = b.video();
  // --- mul/div ---
  auto op = [&](uint16_t x, uint16_t y, bool sg) {
    b.write(0xC05C, sg ? 1 : 0);
    b.write(0xC050, (uint8_t)x); b.write(0xC051, (uint8_t)(x >> 8));
    b.write(0xC052, (uint8_t)y); b.write(0xC053, (uint8_t)(y >> 8));
  };
  auto r16 = [&](uint16_t a) { return (uint16_t)(b.read(a) | (b.read(a + 1) << 8)); };
  auto r32 = [&](uint16_t a) { return (uint32_t)r16(a) | ((uint32_t)r16(a + 2) << 16); };
  op(1000, 7, false);
  check(r32(0xC054) == 7000 && r16(0xC058) == 142 && r16(0xC05A) == 6, "mul/div: 1000 y 7");
  op(65535, 65535, false);
  check(r32(0xC054) == 0xFFFE0001u, "mul: 65535*65535");
  op((uint16_t)-1000, 7, true);
  check(r32(0xC054) == (uint32_t)-7000 && r16(0xC058) == (uint16_t)-142 && r16(0xC05A) == (uint16_t)-6,
        "mul/div con signo: -1000 y 7");
  op(1000, (uint16_t)-7, true);
  check(r16(0xC058) == (uint16_t)-142 && r16(0xC05A) == 6, "div con signo: 1000 / -7");
  op(0x8000, 0xFFFF, true);
  check(r16(0xC058) == 0x8000 && r16(0xC05A) == 0, "div con signo: -32768 / -1");
  op(1234, 0, false);
  check(r16(0xC058) == 0xFFFF && r16(0xC05A) == 1234 && b.read(0xC05C) == 0x40, "div por 0");
  b.write(0xC05C, 0);

  // --- colisión sprite<->sprite ---
  for (int n = 0; n < 200 && !(b.read(0xD803) & 0x10); n++) b.tick(10);   // init
  auto vid = [&](int dir, uint8_t area, uint8_t d) {
    b.write(0xD800, (uint8_t)dir); b.write(0xD801, (uint8_t)(area | (dir >> 8))); b.write(0xD802, d);
  };
  for (int f = 0; f < 8; f++) { vid(24 + f, 0xC8, 0xFF); vid(24 + f, 0xE8, 0x00); }
  for (int s = 0; s < 32; s++) vid(s * 5 + 1, 0xC0, 248);
  auto spr = [&](int s, int x, int y) {
    vid(s * 5, 0xC0, (uint8_t)x); vid(s * 5 + 1, 0xC0, (uint8_t)y);
    vid(s * 5 + 2, 0xC0, 3); vid(s * 5 + 3, 0xC0, 0);
  };
  spr(0, 50, 60); spr(1, 54, 60); spr(2, 100, 60);
  spr(5, 200, 100); spr(9, 204, 104);
  spr(7, 150, 60); spr(8, 158, 60);
  spr(20, 10, 200); spr(21, 12, 200); spr(22, 14, 200);
  for (int n = 0; n < 12000; n++) b.tick(10);   // 2 frames
  check(b.read(0xD821) == 0x23 && b.read(0xD822) == 0x02 && b.read(0xD823) == 0x70 &&
        b.read(0xD824) == 0x00, "colisión: máscara 23 02 70 00");
  check(b.read(0xD803) & 0x08, "colisión: STATUS bit 3");
  spr(1, 80, 60); spr(5, 0, 248); spr(20, 0, 248); spr(21, 0, 248);
  for (int n = 0; n < 12000; n++) b.tick(10);   // 2 frames
  check(v->sprite_collisions() == 0 && !(b.read(0xD803) & 0x08), "colisión: separados -> 0");

  // --- IRQ de vídeo ---
  check(!b.irq_asserted(), "irq: apagada tras el reset");
  check(b.read(0xD820) & 0x01, "irq: VBLANK pendiente aunque esté apagada");
  b.write(0xD820, 3); b.write(0xD81F, 100); b.write(0xD81E, 3);
  check(!b.irq_asserted(), "irq: nada pendiente tras el acuse");
  int guard = 0;
  while (!b.irq_asserted() && guard++ < 200000) b.tick(1);
  const uint8_t st = b.read(0xD820);
  check(st == 0x02 || st == 0x01, "irq: llega una (línea o VBLANK)");
  b.write(0xD820, st);
  check(!b.irq_asserted(), "irq: el acuse la baja");
  guard = 0;
  while (!b.irq_asserted() && guard++ < 200000) b.tick(1);
  const uint8_t st2 = b.read(0xD820);
  check(st2 != st && (st2 == 0x01 || st2 == 0x02), "irq: luego llega la otra");
  b.write(0xD820, 3); b.write(0xD81E, 0);
  b.reset_placa();
  check(b.read(0xD81E) == 0xFF || !v->irq(), "irq: el reset la apaga");
}

// Fase 26: 48 sprites. Los 32-47 van detrás de los 32 de siempre ($D9A0-$D9EF,
// direcciones 160-239 del puerto, colisión en $D826-$D827) y un programa de 32
// sprites no los ve: el reset y el SETUP los ocultan, la copia de la sombra
// solo los lleva si el programa escribió en $D9A0-$D9EF, y ocultos no dan
// SOLID_HIT.
static void test_fase26() {
  Maquina k({0xEA});
  Bus& b = k.bus;
  Video* v = b.video();
  for (int n = 0; n < 200 && !(b.read(0xD803) & 0x10); n++) b.tick(10);   // init
  auto frames = [&](int n) { for (int i = 0; i < n * 6000; i++) b.tick(10); };
  auto vid = [&](int dir, uint8_t area, uint8_t d) {
    b.write(0xD800, (uint8_t)dir); b.write(0xD801, (uint8_t)(area | (dir >> 8))); b.write(0xD802, d);
  };
  check(v->oam()[32 * 5 + 1] == 0xFF && v->oam()[47 * 5 + 1] == 0xFF, "48: el reset oculta 32-47");
  check(!v->oam_ext(), "48: tras el reset, la copia es de 160 bytes");

  // sombra 0-159 escrita: la copia no toca 32-47
  for (int i = 0; i < 160; i++) b.write((uint16_t)(0xD900 + i), (uint8_t)(i ^ 0x5A));
  b.write(0xD81D, 0);
  frames(2);
  check(v->oam()[0] == 0x5A && v->oam()[159] == (0x9F ^ 0x5A) && v->oam()[161] == 0xFF,
        "48: copia de 160 sin tocar los sprites 32-47");
  // una escritura en $D9A0-$D9EF: la copia lleva los 240
  for (int i = 160; i < 240; i++) b.write((uint16_t)(0xD900 + i), (uint8_t)i);
  check(v->oam_ext() && b.read(0xD9EF) == 239, "48: escrita la sombra 32-47 (se lee)");
  b.write(0xD81D, 0);
  frames(2);
  check(v->oam()[161] == 161 && v->oam()[239] == 239, "48: copia de 240");
  // SETUP: oculta 32-47 y vuelve a la copia de 160
  b.write(0xD816, 1);
  for (int n = 0; n < 200 && !(b.read(0xD803) & 0x10); n++) b.tick(10);
  check(!v->oam_ext() && v->oam()[161] == 0xFF && v->oam()[236] == 0xFF &&
        v->oam()[1] == (1 ^ 0x5A), "48: el SETUP oculta 32-47 y no toca 0-31");
  b.write(0xD81D, 0);
  frames(2);
  check(v->oam()[161] == 0xFF, "48: tras el SETUP la copia vuelve a ser de 160");

  // puerto: direcciones 160-239; 240 se ignora
  vid(239, 0xC0, 0x24);
  vid(240, 0xC0, 0x99);
  check(v->oam()[239] == 0x24 && v->oam()[0] == 0x5A, "48: puerto 239 si, 240 no");

  // colisión de 32-47 en $D826-$D827 (sin leer FADE en $D825)
  for (int f = 0; f < 8; f++) { vid(24 + f, 0xC8, 0xFF); vid(24 + f, 0xE8, 0x00); }   // patrón 3
  auto spr = [&](int s, int x, int y) {
    vid(s * 5, 0xC0, (uint8_t)x); vid(s * 5 + 1, 0xC0, (uint8_t)y);
    vid(s * 5 + 2, 0xC0, 3); vid(s * 5 + 3, 0xC0, 0); vid(s * 5 + 4, 0xC0, 0);
  };
  for (int s = 0; s < 48; s++) spr(s, 100, 248);
  spr(0, 50, 60); spr(33, 54, 60);
  spr(46, 150, 100); spr(47, 152, 102);
  frames(2);
  check(b.read(0xD821) == 0x01 && b.read(0xD822) == 0 && b.read(0xD823) == 0 &&
        b.read(0xD824) == 0 && b.read(0xD826) == 0x02 && b.read(0xD827) == 0xC0,
        "48: colisión 01 00 00 00 | 02 C0");
  check(v->sprite_collisions() == ((1ull << 0) | (1ull << 33) | (1ull << 46) | (1ull << 47)),
        "48: máscara de 48 bits");

  // SOLID_HIT: la celda (31,0) sólida. Un sprite 32-47 oculto encima no
  // cuenta; uno de los 0-31 oculto sí, como siempre.
  for (int s = 0; s < 48; s++) spr(s, 100, 248);
  vid(31 * 64, 0x40, 0x10);
  spr(40, 0, 0xFF);
  frames(2);
  check(!(b.read(0xD803) & 0x20), "48: el sprite 40 oculto no da SOLID_HIT");
  spr(5, 0, 0xFF);
  frames(2);
  check(b.read(0xD803) & 0x20, "48: el sprite 5 oculto si (como siempre)");
  spr(5, 100, 248);
  vid(30 * 64, 0x40, 0x10);
  spr(40, 0, 240);       // Y = 240: oculto, no cuenta (su celda (30,0) es sólida)
  frames(2);
  check(!(b.read(0xD803) & 0x20), "48: con Y = 240 el sprite 40 tampoco");
  spr(40, 0, 230);       // visible y su punto cae en la fila 28: no sólida
  vid(28 * 64 + 0, 0x40, 0x10);
  frames(2);
  check(b.read(0xD803) & 0x20, "48: el sprite 40 visible si da SOLID_HIT");
}

// Fase 27: puerto de VRAM con lectura. $D802 se lee; $D82E es el paso y
// $D82F lee/escribe y avanza (patrones: plano 0/1 alternados, avanza tras el 1).
static void test_fase27() {
  Maquina k({0xEA});
  Bus& b = k.bus;
  for (int n = 0; n < 200 && !(b.read(0xD803) & 0x10); n++) b.tick(10);   // init
  auto dir = [&](uint8_t area, int a) {
    b.write(0xD800, (uint8_t)a); b.write(0xD801, (uint8_t)(area | (a >> 8)));
  };
  bool ok = true;
  dir(0x00, 0x400);
  for (int i = 0; i < 64; i++) b.write(0xD82F, (uint8_t)(i ^ 0x5A));
  dir(0x00, 0x400);
  for (int i = 0; i < 64; i++) if (b.read(0xD82F) != (uint8_t)(i ^ 0x5A)) ok = false;
  check(ok, "27: 64 bytes del tilemap con $D82F");
  dir(0x00, 0x500); b.write(0xD802, 0x33);
  check(b.read(0xD802) == 0x33 && b.read(0xD802) == 0x33, "27: $D802 lee y no avanza");
  b.write(0xD82E, 64);
  dir(0x00, 0x405);
  for (int i = 0; i < 30; i++) b.write(0xD82F, (uint8_t)(0x80 + i));
  b.write(0xD82E, 1);
  ok = true;
  for (int i = 0; i < 30; i++) { dir(0x00, 0x405 + i * 64); if (b.read(0xD802) != 0x80 + i) ok = false; }
  check(ok, "27: columna con paso 64");
  const int a = (300 - 256) * 8;
  dir(0x90, a);
  for (int i = 0; i < 8; i++) { b.write(0xD82F, (uint8_t)(0x10 + i)); b.write(0xD82F, (uint8_t)(0xE0 + i)); }
  dir(0x90, a);
  ok = true;
  for (int i = 0; i < 8; i++) {
    if (b.read(0xD82F) != 0x10 + i) ok = false;
    if (b.read(0xD82F) != 0xE0 + i) ok = false;
  }
  check(ok, "27: patron 300 (banco 1) con planos alternados");
  dir(0xB0, a + 3);
  check(b.read(0xD802) == 0xE3, "27: $D802 lee el plano de pat_hi");
  dir(0x00, 0x7FF); b.write(0xD82F, 0x77); b.write(0xD82F, 0x88);
  dir(0x00, 0);
  check(b.read(0xD802) == 0x88, "27: la direccion da la vuelta de 2047 a 0");
  dir(0xC0, 0); b.write(0xD802, 0x55);
  check(b.read(0xD802) == 0, "27: la OAM no se lee (0)");
}

// Fase 28: LS_COUNT ($D828). Cada LS_HI copia el valor en LS_COUNT lineas
// (0 = 256, sin pasar de la 255) y LS_LINE avanza LS_COUNT (satura en 255).
static void test_fase28() {
  Maquina k({0xEA});
  Bus& b = k.bus;
  Video* v = b.video();
  auto put = [&](int tabla, int linea, int n, int valor) {
    b.write(0xD828, (uint8_t)n); b.write(0xD81A, (uint8_t)linea);
    b.write(0xD81B, (uint8_t)valor); b.write(0xD81C, (uint8_t)((tabla << 7) | (valor >> 8)));
  };
  put(0, 10, 80, 0x123);
  check(v->line_scroll(0, 9) == 0 && v->line_scroll(0, 10) == 0x123 &&
        v->line_scroll(0, 89) == 0x123 && v->line_scroll(0, 90) == 0, "28: 80 lineas con una escritura");
  b.write(0xD81B, 0x45); b.write(0xD81C, 0x80);       // sigue en la 90, tabla Y
  check(v->line_scroll(1, 90) == 0x45 && v->line_scroll(1, 169) == 0x45 &&
        v->line_scroll(1, 170) == 0, "28: LS_LINE avanzo 80 y LS_COUNT se mantiene");
  put(0, 200, 0, 0x7FF);                               // 256: hasta la 255
  check(v->line_scroll(0, 255) == 0x7FF && v->line_scroll(0, 0) == 0, "28: 0 = 256, sin dar la vuelta");
  b.write(0xD828, 1); b.write(0xD81B, 0x11); b.write(0xD81C, 0x00);
  check(v->line_scroll(0, 255) == 0x11, "28: LS_LINE quedo saturada en 255");
  put(1, 5, 1, 0x22);
  check(v->line_scroll(1, 5) == 0x22 && v->line_scroll(1, 6) == 0, "28: con LS_COUNT = 1, una linea");
  b.reset_placa();
  b.write(0xD81A, 30); b.write(0xD81B, 0x33); b.write(0xD81C, 0x00);
  check(v->line_scroll(0, 30) == 0x33 && v->line_scroll(0, 31) == 0x123, "28: el reset deja LS_COUNT = 1");
}

// Fase 24: fundido ($D825). Se aplica al empezar el VBLANK, con la fórmula de
// la tabla del core: round(c*k/15), k = 15 - nivel (a blanco, sobre 15 - c).
static void test_fase24() {
  Maquina k({0xEA});
  Bus& b = k.bus;
  Video* v = b.video();
  for (int n = 0; n < 200 && !(b.read(0xD803) & 0x10); n++) b.tick(10);   // init
  b.write(0xD813, 15); b.write(0xD814, 0xC4); b.write(0xD815, 0x08);     // BG_COLOR = $8C4
  std::vector<uint32_t> fb(Video::W * Video::H);
  auto px = [&]() { v->render_inmediato(fb.data()); return fb[200 * Video::W + 300]; };
  auto frame = [&]() { for (int n = 0; n < 6000; n++) b.tick(10); };
  check(px() == 0xFF88CC44u, "fade: 0 = color normal");
  b.write(0xD825, 0x08);
  check(px() == 0xFF88CC44u && v->fade_aplicado() == 0, "fade: no cambia hasta el VBLANK");
  frame();
  check(px() == 0xFF446622u, "fade: nivel 8 a negro ($8C4 -> $462)");
  b.write(0xD825, 0x18); frame();
  check(px() == 0xFFCCEEAAu, "fade: nivel 8 a blanco ($8C4 -> $CEA)");
  b.write(0xD825, 0x0F); frame();
  check(px() == 0xFF000000u, "fade: nivel 15 a negro = negro");
  b.write(0xD825, 0x1F); frame();
  check(px() == 0xFFFFFFFFu, "fade: nivel 15 a blanco = blanco");
  b.reset_placa(); frame();
  check(v->fade() == 0 && px() == 0xFF88CC44u, "fade: el reset vuelve a 0");
}

// Fase 25: bancos de PSRAM (ventana $E000-$EFFF y puerto $C063-$C067).
static void test_fase25() {
  Maquina k({0xEA});
  Bus& b = k.bus;
  check(b.read(0xC060) == 8 && b.read(0xC061) == 0, "bancos: la ventana arranca en el banco 8");
  b.write(0xE000, 0x77);
  check(b.psram()->fis(0x8000) == 0x77, "bancos: banco 8 = $008000");
  b.write(0xC060, 0xE8); b.write(0xC061, 0xFF);           // banco 1000 (10 bits)
  check(b.read(0xC061) == 3, "bancos: WIN_HI tiene 2 bits");
  b.write(0xE123, 0x22);
  check(b.psram()->fis(1000u * 4096 + 0x123) == 0x22, "bancos: la ventana escribe en el banco 1000");
  check(b.read(0xDFFF) == 0xFF && b.read(0xF123) == 0xFF, "bancos: la ventana es solo $E000-$EFFF");
  b.write(0xC063, 0x23); b.write(0xC064, 0x81); b.write(0xC065, 0x3E);   // 1000*4096+$123 = $3E8123
  check(b.read(0xC067) == 0x22 && b.read(0xC067) == 0x22, "bancos: PEEK lee sin avanzar");
  check(b.read(0xC066) == 0x22 && b.read(0xC063) == 0x24, "bancos: DATA avanza el puntero");
  b.write(0xC063, 0xFF); b.write(0xC064, 0xFF); b.write(0xC065, 0xFF);
  b.write(0xC066, 0x5A);
  check(b.read(0xC065) == 0 && b.read(0xC064) == 0 && b.read(0xC063) == 0 &&
        b.psram()->fis(0x3FFFFF) == 0x5A, "bancos: el puntero da la vuelta en 4 MB");
  b.write(0x0900, 0x99);
  b.write(0xC063, 0x00); b.write(0xC064, 0x09); b.write(0xC065, 0);
  check(b.read(0xC066) == 0x99, "bancos: el puerto ve la RAM normal en $0900");
  b.reset_placa();
  check(b.read(0xC060) == 8 && b.read(0xE000) == 0x77 && b.read(0xC063) == 0,
        "bancos: el reset vuelve al banco 8 y al puntero 0");
}

int main() {
  std::printf("test_perif\n");
  test_cpu();
  test_timer_irq();
  test_uart();
  test_sd();
  test_ram();
  test_spi();
  test_reset_placa();
  test_sid_muestras();
  test_oam_sombra();
  test_fase23();
  test_fase24();
  test_fase25();
  test_fase26();
  test_fase27();
  test_fase28();
  std::printf(fallos ? "test_perif: %d FALLOS\n" : "test_perif: OK\n", fallos);
  return fallos ? 1 : 0;
}
