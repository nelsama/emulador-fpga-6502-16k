#include "bus.h"

#include "gpio_uart.h"
#include "math_unit.h"
#include "psram_bank.h"
#include "ram_rom.h"
#include "sid.h"
#include "spi_sd.h"
#include "timer.h"
#include "uart.h"
#include "video/video.h"

Bus::Bus() {
  auto ram = std::make_unique<RamRom>();
  auto vid = std::make_unique<Video>();
  auto s   = std::make_unique<Sid>();
  auto sd  = std::make_unique<SpiSd>();
  auto gp  = std::make_unique<Gpio>();
  auto tm  = std::make_unique<Timer>();
  auto ua  = std::make_unique<Uart>();
  auto mu  = std::make_unique<MathUnit>();
  auto pb  = std::make_unique<PsramBank>(ram.get());

  ram_rom_ = ram.get();
  video_   = vid.get();
  sid_     = s.get();
  spi_     = sd.get();
  gpio_    = gp.get();
  timer_   = tm.get();
  uart_    = ua.get();
  math_    = mu.get();
  psram_   = pb.get();

  devices_.push_back(std::move(pb));
  devices_.push_back(std::move(ram));
  devices_.push_back(std::move(vid));
  devices_.push_back(std::move(s));
  devices_.push_back(std::move(sd));
  devices_.push_back(std::move(gp));
  devices_.push_back(std::move(tm));
  devices_.push_back(std::move(ua));
  devices_.push_back(std::move(mu));
}

Bus::~Bus() = default;

uint8_t Bus::read(uint16_t addr) {
  if (addr >= 0xFFFA) {
    return read_rom_vector(addr);
  }
  for (auto& d : devices_) {
    bool resp = false;
    uint8_t v = d->read(addr, resp);
    if (resp) return v;
  }
  return 0xFF;
}

void Bus::write(uint16_t addr, uint8_t data) {
  for (auto& d : devices_) {
    bool resp = false;
    d->write(addr, data, resp);
    if (resp) return;
  }
}

uint8_t Bus::read_rom_vector(uint16_t addr) {
  // $FFFA-$FFFF mapean a ROM física $BFFA-$BFFF ($8000 + $3FFA + idx).
  uint16_t rom_addr = 0x8000 + 0x3FFA + (addr - 0xFFFA);
  bool resp = false;
  return ram_rom_->read(rom_addr, resp);
}

bool Bus::irq_asserted() const { return uart_->irq() || timer_->irq() || video_->irq(); }

void Bus::tick(uint32_t cpu_cycles) {
  uart_->tick(cpu_cycles);
  timer_->tick(cpu_cycles);
  spi_->tick(cpu_cycles);
  sid_->tick(cpu_cycles);
  video_->tick_cpu(cpu_cycles);
}

void Bus::reset_placa() {
  uart_->reset_placa();
  timer_->reset();
  spi_->reset();
  gpio_->reset_placa();
  sid_->reset();
  video_->reset_placa();
  math_->reset();
  psram_->reset();
}
