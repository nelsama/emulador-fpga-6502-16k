#pragma once

#include <cstdint>

#include "device.h"

// Multiplicador / divisor por hardware ($C050-$C05F), réplica de math_unit.vhd.
//   $C050-$C051 A (R/W)   $C052-$C053 B (R/W)
//   $C054-$C057 A*B, 32 bits (R)
//   $C058-$C059 A/B (R)   $C05A-$C05B A%B (R)
//   $C05C CTRL: bit0 SIGNED (R/W); bit6 DIV0, bit7 BUSY (R)
// En el FPGA la división tarda 5 ciclos de clk_sys tras la última escritura
// (2,5 ciclos de CPU); ninguna instrucción puede leer antes, así que aquí el
// resultado es inmediato y BUSY se lee siempre a 0.
class MathUnit : public Device {
public:
  bool decodes(uint16_t addr) const override { return (addr & 0xFFF0) == 0xC050; }
  uint8_t read(uint16_t addr, bool& resp) override;
  void write(uint16_t addr, uint8_t data, bool& resp) override;
  void reset() { a_ = b_ = 0; sgn_ = false; }

private:
  uint16_t a_ = 0, b_ = 0;
  bool sgn_ = false;
};
