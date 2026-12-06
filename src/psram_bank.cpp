#include "psram_bank.h"

#include "ram_rom.h"

PsramBank::PsramBank(RamRom* ram) : ram_(ram), mem_(BYTES, 0) {}

uint8_t& PsramBank::fis(uint32_t a) {
  a &= BYTES - 1;
  if (a >= 0x0800 && a < 0x8000) return ram_->ram()[a];   // RAM normal
  return mem_[a];
}

bool PsramBank::decodes(uint16_t addr) const {
  return (addr & 0xFFF0) == 0xC060 || (addr & 0xF000) == 0xE000;
}

uint8_t PsramBank::read(uint16_t addr, bool& resp) {
  if (!decodes(addr)) { resp = false; return 0; }
  resp = true;
  if (addr >= 0xE000) return fis((uint32_t)win_bk_ * 4096 + (addr & 0x0FFF));
  switch (addr & 0x0F) {
    case 0x0: return (uint8_t)win_bk_;
    case 0x1: return (uint8_t)(win_bk_ >> 8);
    case 0x3: return (uint8_t)ptr_;
    case 0x4: return (uint8_t)(ptr_ >> 8);
    case 0x5: return (uint8_t)(ptr_ >> 16);
    case 0x6: { uint8_t v = fis(ptr_); ptr_ = (ptr_ + 1) & (BYTES - 1); return v; }
    case 0x7: return fis(ptr_);
    default:  return 0;
  }
}

void PsramBank::write(uint16_t addr, uint8_t data, bool& resp) {
  if (!decodes(addr)) { resp = false; return; }
  resp = true;
  if (addr >= 0xE000) { fis((uint32_t)win_bk_ * 4096 + (addr & 0x0FFF)) = data; return; }
  switch (addr & 0x0F) {
    case 0x0: win_bk_ = (uint16_t)((win_bk_ & 0x300) | data); break;
    case 0x1: win_bk_ = (uint16_t)((win_bk_ & 0xFF) | ((data & 3) << 8)); break;
    case 0x3: ptr_ = (ptr_ & 0x3FFF00) | data; break;
    case 0x4: ptr_ = (ptr_ & 0x3F00FF) | ((uint32_t)data << 8); break;
    case 0x5: ptr_ = (ptr_ & 0x00FFFF) | ((uint32_t)(data & 0x3F) << 16); break;
    case 0x6: fis(ptr_) = data; ptr_ = (ptr_ + 1) & (BYTES - 1); break;
    case 0x7: fis(ptr_) = data; break;
    default: break;
  }
}
