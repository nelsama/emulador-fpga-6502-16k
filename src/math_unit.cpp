#include "math_unit.h"

uint8_t MathUnit::read(uint16_t addr, bool& resp) {
  if (!decodes(addr)) { resp = false; return 0; }
  resp = true;
  // Producto 17x17 con signo, como el DSP: con SIGNED=0 los operandos son
  // positivos.
  const int32_t ea = sgn_ ? (int16_t)a_ : (int32_t)a_;
  const int32_t eb = sgn_ ? (int16_t)b_ : (int32_t)b_;
  const uint32_t p = (uint32_t)((int64_t)ea * eb);
  // División con resto sobre los valores absolutos y corrección de signos
  // (cociente truncado hacia 0, resto con el signo de A). Por 0: cociente
  // $FFFF (negado si A < 0 con signo) y resto = A.
  const bool na = sgn_ && (a_ & 0x8000), nb = sgn_ && (b_ & 0x8000);
  const uint16_t ua = na ? (uint16_t)(0 - a_) : a_;
  const uint16_t ub = nb ? (uint16_t)(0 - b_) : b_;
  uint16_t q = ub ? (uint16_t)(ua / ub) : 0xFFFF;
  uint16_t r = ub ? (uint16_t)(ua % ub) : ua;
  if (na != nb) q = (uint16_t)(0 - q);
  if (na) r = (uint16_t)(0 - r);
  switch (addr & 0x0F) {
    case 0x0: return (uint8_t)a_;
    case 0x1: return (uint8_t)(a_ >> 8);
    case 0x2: return (uint8_t)b_;
    case 0x3: return (uint8_t)(b_ >> 8);
    case 0x4: return (uint8_t)p;
    case 0x5: return (uint8_t)(p >> 8);
    case 0x6: return (uint8_t)(p >> 16);
    case 0x7: return (uint8_t)(p >> 24);
    case 0x8: return (uint8_t)q;
    case 0x9: return (uint8_t)(q >> 8);
    case 0xA: return (uint8_t)r;
    case 0xB: return (uint8_t)(r >> 8);
    case 0xC: return (uint8_t)((b_ == 0 ? 0x40 : 0) | (sgn_ ? 1 : 0));
    default:  return 0;
  }
}

void MathUnit::write(uint16_t addr, uint8_t data, bool& resp) {
  if (!decodes(addr)) { resp = false; return; }
  resp = true;
  switch (addr & 0x0F) {
    case 0x0: a_ = (uint16_t)((a_ & 0xFF00) | data); break;
    case 0x1: a_ = (uint16_t)((a_ & 0x00FF) | (data << 8)); break;
    case 0x2: b_ = (uint16_t)((b_ & 0xFF00) | data); break;
    case 0x3: b_ = (uint16_t)((b_ & 0x00FF) | (data << 8)); break;
    case 0xC: sgn_ = (data & 1) != 0; break;
    default: break;
  }
}
