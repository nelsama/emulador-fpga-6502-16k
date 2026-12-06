#pragma once

#include <cstdint>
#include <vector>

#include "device.h"

class RamRom;

// Bancos de PSRAM ($C060-$C06F y ventana $E000-$EFFF), réplica de
// bank_unit.vhd (Fase 25).
//   $C060/$C061 banco de la ventana (10 bits, bancos de 4 KB, 0-1023)
//   $C063-$C065 puntero del puerto (22 bits)
//   $C066 DATA: lee/escribe en el puntero y le suma 1
//   $C067 PEEK: lee/escribe en el puntero sin moverlo
// La PSRAM física es de 4 MB; $0800-$7FFF es la RAM normal del CPU
// (bancos 0-7), compartida con RamRom.
class PsramBank : public Device {
public:
  static constexpr uint32_t BYTES = 4u << 20;

  explicit PsramBank(RamRom* ram);

  bool decodes(uint16_t addr) const override;
  uint8_t read(uint16_t addr, bool& resp) override;
  void write(uint16_t addr, uint8_t data, bool& resp) override;
  void reset() { win_bk_ = 8; ptr_ = 0; }

  uint8_t& fis(uint32_t a);   // byte físico (22 bits)

private:
  RamRom* ram_;
  std::vector<uint8_t> mem_;
  uint16_t win_bk_ = 8;
  uint32_t ptr_ = 0;
};
