#include "sd_card.h"

#include <algorithm>
#include <cstring>

// ============================================================================
//  Protocolo SPI de tarjeta SD (SPI mode, SD spec v2.00)
// ============================================================================
//  Comandos relevantes:
//    CMD0   (0x40) GO_IDLE_STATE             -> R1 = 0x01
//    CMD8   (0x48) SEND_IF_COND  [7:0]=arg   -> R7 (R1 + 4 bytes)
//    CMD9   (0x49) SEND_CSD                  -> R1 + bloque de 16
//    CMD10  (0x4A) SEND_CID                  -> R1 + bloque de 16
//    CMD16  (0x50) SET_BLOCKLEN              -> R1 = 0x00
//    CMD17  (0x51) READ_SINGLE_BLOCK         -> R1 + 0xFE + 512 B + CRC
//    CMD18  (0x52) READ_MULTIPLE_BLOCK       -> R1 + 0xFE + 512 B ...
//    CMD24  (0x58) WRITE_BLOCK               -> R1, luego 0xFE + datos
//    CMD25  (0x59) WRITE_MULTIPLE_BLOCK      -> idem
//    CMD55  (0x77) APP_CMD                   -> R1 = 0x01
//    CMD58  (0x7A) READ_OCR                  -> R1 + OCR (bit30=CCS)
//    ACMD41 (0x69) SD_SEND_OP_COND           -> R1 = 0x00 cuando lista
//    ACMD41 con HCS: inicializa como SDHC
// ============================================================================

SdCardImpl::~SdCardImpl() {
  // Cada sector ya se vuelca al escribirlo: solo se reescribe la imagen entera si
  // quedó algo sin guardar. Hacerlo siempre pisaba cambios hechos desde fuera.
  if (dirty_) save();
  if (file_) {
    std::fclose(static_cast<FILE*>(file_));
    file_ = nullptr;
  }
}

static void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static uint16_t get16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

// ---------------------------------------------------------------------------
//  Gestión de la imagen
// ---------------------------------------------------------------------------

bool SdCardImpl::open(const std::string& path, uint32_t size_mb) {
  std::vector<uint8_t> nueva;
  FILE* f = std::fopen(path.c_str(), "rb");
  if (f) {
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    bool ok = n >= 1024 || n == 0;
    if (ok && n > 0) {
      nueva.resize((size_t)n);
      ok = std::fread(nueva.data(), 1, (size_t)n, f) == (size_t)n;
    }
    std::fclose(f);
    if (!ok) {
      // Nunca reformatear un archivo que ya existe: podría ser otra cosa.
      std::fprintf(stderr, "SD: %s no es una imagen valida (no se toca)\n", path.c_str());
      return false;
    }
  }
  // A partir de aquí se sustituye la imagen anterior.
  if (dirty_) save();
  if (file_) {
    std::fclose(static_cast<FILE*>(file_));
    file_ = nullptr;
  }
  deselect();
  app_cmd_ = initialized_ok_ = sdhc_ = false;
  path_ = path;
  img_.swap(nueva);
  if (!img_.empty()) return mount();

  format(size_mb);
  return save();
}

bool SdCardImpl::save() {
  if (img_.empty() || path_.empty()) return false;
  FILE* f = static_cast<FILE*>(file_);
  bool own = false;
  if (!f) {
    f = std::fopen(path_.c_str(), "wb");
    if (!f) return false;
    own = true;
  } else {
    std::fseek(f, 0, SEEK_SET);
  }
  bool ok = std::fwrite(img_.data(), 1, img_.size(), f) == img_.size();
  ok = std::fflush(f) == 0 && ok;
  if (own) ok = std::fclose(f) == 0 && ok;
  if (ok) dirty_ = false;
  else std::fprintf(stderr, "SD: error al guardar %s\n", path_.c_str());
  return ok;
}

// Escribe un solo sector en disco sin reescribir toda la imagen.
//
// IMPORTANTE: el fichero se mantiene abierto entre escrituras. En Windows,
// abrir y cerrar el fichero en cada sector (32 KB/s durante un SAVE) bloquea el
// hilo de emulación varios ms cada vez, y eso corta el audio.
void SdCardImpl::flush_sector(uint32_t sector) {
  if (img_.empty() || path_.empty() || sector >= img_.size() / 512) return;
  if (!file_) {
    file_ = std::fopen(path_.c_str(), "r+b");
    if (!file_) {
      dirty_ = true; // se reintenta al cerrar
      return;
    }
  }
  FILE* f = static_cast<FILE*>(file_);
  std::fseek(f, (long)sector * 512, SEEK_SET);
  const bool escrito = std::fwrite(img_.data() + (size_t)sector * 512, 1, 512, f) == 512;
  // Volcar al sistema operativo (sin cerrar) para no perder datos, sin la
  // penalización de cerrar/abrir el fichero.
  if (std::fflush(f) != 0 || !escrito) dirty_ = true;
}

// ---------------------------------------------------------------------------
//  FAT16/FAT32 (el formato del monitor desde la v3.0.0)
// ---------------------------------------------------------------------------
//  Igual que el monitor: primera particion del MBR (o la imagen entera si no
//  tiene MBR), solo el directorio raiz, nombres 8.3 y archivos de hasta 4 MB
//  (LOAD lee 65535 bytes; PLOAD, v3.7.0, todo). Las imagenes nuevas se crean
//  con MBR y una particion FAT16 en
//  el sector 2048, como un PC.
// ---------------------------------------------------------------------------

static uint32_t get32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void put32(uint8_t* p, uint32_t v) {
  put16(p, (uint16_t)v);
  put16(p + 2, (uint16_t)(v >> 16));
}

void SdCardImpl::format(uint32_t size_mb) {
  // Minimo 4 MB: la particion empieza en el sector 2048 (1 MB) y una FAT16
  // necesita al menos 4085 clusters (el monitor no acepta FAT12). Con menos,
  // la particion quedaria fuera de la imagen.
  if (size_mb < 4) {
    std::fprintf(stderr, "SD: %u MB es poco para FAT16; se crea de 4 MB\n", size_mb);
    size_mb = 4;
  }
  sectors_ = size_mb * 1024 * 2; // 512 B por sector
  img_.assign((size_t)sectors_ * 512, 0);
  mounted_ = true;

  const uint32_t part = 2048;
  const uint32_t total = sectors_ - part;
  // Sectores por cluster: el menor que deja la FAT16 por debajo de 65525 clusters.
  uint32_t spc = 1;
  while (total / spc >= 65525 && spc < 64) spc *= 2;
  const uint32_t root_entries = 512, root_secs = root_entries / 16;
  uint32_t fatsz = 1;
  for (;;) {
    const uint32_t ncl = (total - 1 - 2 * fatsz - root_secs) / spc;
    if (fatsz * 256 >= ncl + 2) break;
    fatsz++;
  }

  uint8_t* mbr = img_.data();
  static const uint8_t pt[8] = {0x00, 0xFE, 0xFF, 0xFF, 0x06, 0xFE, 0xFF, 0xFF};
  std::memcpy(mbr + 0x1BE, pt, 8);
  put32(mbr + 0x1C6, part);
  put32(mbr + 0x1CA, total);
  mbr[510] = 0x55;
  mbr[511] = 0xAA;

  uint8_t* b = img_.data() + (size_t)part * 512;
  static const uint8_t jmp[11] = {0xEB, 0x3C, 0x90, 'M', 'S', 'W', 'I', 'N', '4', '.', '1'};
  std::memcpy(b, jmp, 11);
  put16(b + 11, 512);
  b[13] = (uint8_t)spc;
  put16(b + 14, 1);                       // reservados
  b[16] = 2;                              // FAT
  put16(b + 17, (uint16_t)root_entries);
  if (total < 65536) put16(b + 19, (uint16_t)total); else put32(b + 32, total);
  b[21] = 0xF8;
  put16(b + 22, (uint16_t)fatsz);
  put16(b + 24, 63);
  put16(b + 26, 255);
  put32(b + 28, part);
  b[36] = 0x80;
  b[38] = 0x29;
  std::memcpy(b + 39, "6502NO NAME    FAT16   ", 23);
  b[510] = 0x55;
  b[511] = 0xAA;
  for (uint32_t k = 0; k < 2; k++) {
    uint8_t* fat = img_.data() + (size_t)(part + 1 + k * fatsz) * 512;
    put16(fat, 0xFFF8);
    put16(fat + 2, 0xFFFF);
  }

  dirty_ = true;
  mount();
  std::printf("SD: imagen FAT16 formateada, %u MB (%u sectores)\n", size_mb, sectors_);
}

bool SdCardImpl::mount() {
  if (img_.size() < 1024) return false;
  sectors_ = (uint32_t)(img_.size() / 512);
  mounted_ = true;
  fs_ok_ = leer_geometria();
  if (fs_ok_) {
    std::printf("SD: %s detectada (%u clusters de %u sectores)\n", fat32_ ? "FAT32" : "FAT16",
                clusters_ - 2, spc_);
  } else if (img_[0] == 'F' && img_[1] == 'M') {
    std::printf("SD: imagen MicroFS: el monitor v3.0.0 usa FAT. Convertirla con\n"
                "    python tools/sd_tool.py convert <imagen>\n");
  } else {
    std::printf("SD: imagen sin FAT (el monitor ofrecera formatearla)\n");
  }
  return true;
}

// Mismas comprobaciones que el monitor (fat.s, probe).
bool SdCardImpl::leer_geometria() {
  auto es_vbr = [&](uint32_t s) {
    if ((size_t)(s + 1) * 512 > img_.size()) return false;
    const uint8_t* p = img_.data() + (size_t)s * 512;
    return get16(p + 11) == 512 && (p[0] == 0xEB || p[0] == 0xE9);
  };
  uint32_t part = 0;
  if (!es_vbr(0)) {
    if (img_[0x1C2] == 0) return false;
    part = get32(img_.data() + 0x1C6);
    if (!es_vbr(part)) return false;
  }
  const uint8_t* b = img_.data() + (size_t)part * 512;
  spc_ = b[13];
  if (spc_ == 0 || (spc_ & (spc_ - 1))) return false;
  num_fats_ = b[16];
  if (num_fats_ == 0) return false;
  fat_start_ = part + get16(b + 14);
  fat32_ = get16(b + 22) == 0;
  fat_size_ = fat32_ ? get32(b + 36) : get16(b + 22);
  root_dir_sectors_ = fat32_ ? 0 : get16(b + 17) / 16;
  root_start_ = fat_start_ + num_fats_ * fat_size_;
  data_start_ = root_start_ + root_dir_sectors_;
  root_cluster_ = fat32_ ? get32(b + 44) : 0;
  const uint32_t total = get16(b + 19) ? get16(b + 19) : get32(b + 32);
  if (part + total < data_start_) return false;
  clusters_ = (part + total - data_start_) / spc_ + 2;
  if (!fat32_ && clusters_ < 4087) return false;  // FAT12
  // El final de la FAT o de los datos no puede salirse de la imagen.
  if ((size_t)(fat_start_ + num_fats_ * fat_size_) * 512 > img_.size()) return false;
  if ((size_t)cluster_to_sector(clusters_) * 512 > img_.size())
    clusters_ = (uint32_t)((img_.size() / 512 - data_start_) / spc_ + 2);
  return true;
}

uint32_t SdCardImpl::fat_get(uint32_t c) const {
  const size_t off = (size_t)fat_start_ * 512 + (size_t)c * (fat32_ ? 4 : 2);
  return fat32_ ? (get32(img_.data() + off) & 0x0FFFFFFF) : get16(img_.data() + off);
}

void SdCardImpl::fat_set(uint32_t c, uint32_t v) {
  for (uint32_t k = 0; k < num_fats_; k++) {
    const size_t off = (size_t)(fat_start_ + k * fat_size_) * 512 + (size_t)c * (fat32_ ? 4 : 2);
    uint8_t* p = img_.data() + off;
    if (fat32_) put32(p, (get32(p) & 0xF0000000) | (v & 0x0FFFFFFF));
    else put16(p, (uint16_t)v);
    flush_sector((uint32_t)(off / 512));
  }
}

bool SdCardImpl::cluster_valido(uint32_t c) const { return c >= 2 && c < clusters_; }

std::vector<uint32_t> SdCardImpl::cadena(uint32_t c) const {
  std::vector<uint32_t> out;
  while (cluster_valido(c) && out.size() < clusters_) {
    out.push_back(c);
    c = fat_get(c);
  }
  return out;
}

std::vector<uint32_t> SdCardImpl::sectores_raiz() const {
  std::vector<uint32_t> out;
  if (!fat32_) {
    for (uint32_t i = 0; i < root_dir_sectors_; i++) out.push_back(root_start_ + i);
  } else {
    for (uint32_t c : cadena(root_cluster_))
      for (uint32_t i = 0; i < spc_; i++) out.push_back(cluster_to_sector(c) + i);
  }
  return out;
}

namespace {

// Normaliza a 8.3 (11 bytes, rellenos con espacios). Devuelve "" si no vale.
//
// - Con punto: el ultimo separa la extension; la base se recorta a 8 y la
//   extension a 3 (un .bin de Windows con nombre largo no se rechaza por un
//   detalle cosmetico) y se quitan los demas puntos.
// - Sin punto: como el monitor, lo que no cabe en el nombre pasa a la
//   extension: `ABCDEFGHBIN` es `ABCDEFGH.BIN`.
std::string normalizar_nombre(const std::string& in) {
  auto valido = [](char c) {
    return c > ' ' && c < 127 && !std::strchr("\\/*?\"<>|:", c);
  };
  auto mayus = [](char c) { return (char)((c >= 'a' && c <= 'z') ? c - 32 : c); };
  std::string out(11, ' ');
  const size_t punto = in.find_last_of('.');
  if (punto == std::string::npos) {
    for (size_t i = 0; i < in.size() && i < 11; i++) {
      if (!valido(in[i])) return "";
      out[i] = mayus(in[i]);
    }
  } else {
    size_t x = 0;
    for (size_t i = 0; i < punto; i++) {
      if (in[i] == '.') continue;
      if (!valido(in[i])) return "";
      if (x < 8) out[x++] = mayus(in[i]);
    }
    x = 8;
    for (size_t i = punto + 1; i < in.size(); i++) {
      if (!valido(in[i])) return "";
      if (x < 11) out[x++] = mayus(in[i]);
    }
  }
  if (out[0] == ' ') return "";
  return out;
}

// Nombre para mostrar, como el LS del monitor: "NOMBRE.EXT" respetando las
// minusculas de Windows (byte 12), y sin punto si son 8+3 para que quepa en 11.
std::string nombre_visible(const uint8_t* e) {
  std::string base, ext;
  for (int i = 0; i < 8 && e[i] != ' '; i++)
    base.push_back((char)((e[12] & 0x08) && e[i] >= 'A' && e[i] <= 'Z' ? e[i] + 32 : e[i]));
  for (int i = 8; i < 11 && e[i] != ' '; i++)
    ext.push_back((char)((e[12] & 0x10) && e[i] >= 'A' && e[i] <= 'Z' ? e[i] + 32 : e[i]));
  if (ext.empty()) return base;
  if (base.size() == 8 && ext.size() == 3) return base + ext;
  return base + "." + ext;
}

}  // namespace

// Recorre el raiz: llama a f(sector, indice, entrada) con cada archivo visible
// (ni borrado, ni nombre largo, ni volumen, directorio, oculto o de sistema).
// Si f devuelve true, se detiene.
template <typename F>
static bool recorrer(const std::vector<uint32_t>& secs, std::vector<uint8_t>& img, F f) {
  for (uint32_t s : secs) {
    if ((size_t)(s + 1) * 512 > img.size()) return false;
    for (int i = 0; i < 16; i++) {
      uint8_t* e = img.data() + (size_t)s * 512 + i * 32;
      if (e[0] == 0) return false;
      if (e[0] == 0xE5 || (e[11] & 0x1E)) continue;
      if (f(s, i, e)) return true;
    }
  }
  return false;
}

uint8_t* SdCardImpl::buscar(const std::string& nombre83, uint32_t* sector) {
  uint8_t* hallado = nullptr;
  recorrer(sectores_raiz(), img_, [&](uint32_t s, int, uint8_t* e) {
    if (std::memcmp(e, nombre83.data(), 11) != 0) return false;
    hallado = e;
    if (sector) *sector = s;
    return true;
  });
  return hallado;
}

// true si el raiz tiene una carpeta (de las que ve el monitor v3.1.0) con ese
// nombre: un archivo no puede llamarse igual.
bool SdCardImpl::hay_carpeta(const std::string& nombre83) const {
  for (uint32_t s : sectores_raiz()) {
    if ((size_t)(s + 1) * 512 > img_.size()) return false;
    for (int i = 0; i < 16; i++) {
      const uint8_t* e = img_.data() + (size_t)s * 512 + i * 32;
      if (e[0] == 0) return false;
      if (e[0] != 0xE5 && (e[11] & 0x1E) == 0x10 && std::memcmp(e, nombre83.data(), 11) == 0)
        return true;
    }
  }
  return false;
}

uint32_t SdCardImpl::primer_cluster(const uint8_t* e) const {
  return get16(e + 26) | (fat32_ ? (uint32_t)get16(e + 20) << 16 : 0);
}

void SdCardImpl::liberar(uint32_t c) {
  for (uint32_t x : cadena(c)) fat_set(x, 0);
}

std::string SdCardImpl::resolver_nombre(const std::string& pedido) const {
  const std::string n = normalizar_nombre(pedido);
  if (n.empty()) return pedido;
  for (const auto& ent : listar_archivos())
    if (normalizar_nombre(ent.nombre) == n) return ent.nombre;
  return pedido;
}

uint32_t SdCardImpl::espacio_libre() const {
  if (!mounted_ || !fs_ok_) return 0;
  uint32_t libres = 0;
  for (uint32_t c = 2; c < clusters_; c++)
    if (fat_get(c) == 0) libres++;
  return libres * spc_ * 512;
}

bool SdCardImpl::leer_archivo(const std::string& nombre_in,
                              std::vector<uint8_t>* datos,
                              std::string* error) const {
  auto fallo = [&](const char* msg) {
    if (error) *error = msg;
    return false;
  };
  if (!mounted_ || !fs_ok_) return fallo("no hay tarjeta FAT montada");
  if (!datos) return fallo("destino nulo");
  const std::string nombre = normalizar_nombre(nombre_in);
  if (nombre.empty()) return fallo("nombre no valido (formato 8.3)");

  // Se lee de la imagen en RAM, no del fichero: es lo mismo que ve la CPU y no
  // depende de que el emulador tenga el fichero abierto para escribir.
  auto* self = const_cast<SdCardImpl*>(this);
  uint8_t* e = self->buscar(nombre, nullptr);
  if (!e) return fallo("no existe");
  const uint32_t bytes = get32(e + 28);   // entero (PLOAD lee mas de 64 KB)
  datos->clear();
  for (uint32_t c : cadena(primer_cluster(e))) {
    const size_t off = (size_t)cluster_to_sector(c) * 512;
    const size_t n = std::min<size_t>((size_t)spc_ * 512, bytes - datos->size());
    datos->insert(datos->end(), img_.begin() + (long)off, img_.begin() + (long)(off + n));
    if (datos->size() >= bytes) break;
  }
  if (datos->size() < bytes) return fallo("archivo corrupto (cadena de clusters corta)");
  return true;
}

std::vector<SdCardImpl::Entrada> SdCardImpl::listar_archivos() const {
  std::vector<Entrada> out;
  if (!mounted_ || !fs_ok_) return out;
  auto* self = const_cast<SdCardImpl*>(this);
  recorrer(sectores_raiz(), self->img_, [&](uint32_t, int, uint8_t* e) {
    Entrada ent;
    ent.nombre = nombre_visible(e);
    const uint32_t c = primer_cluster(e);
    ent.sector = cluster_valido(c) ? cluster_to_sector(c) : 0;
    ent.bytes = std::min<uint32_t>(get32(e + 28), 0xFFFF);
    ent.sectores = (uint32_t)cadena(c).size() * spc_;
    out.push_back(ent);
    return false;
  });
  return out;
}

bool SdCardImpl::agregar_archivo(const std::string& nombre_in,
                                 const std::vector<uint8_t>& datos,
                                 std::string* error) {
  auto fallo = [&](const char* msg) {
    if (error) *error = msg;
    return false;
  };
  if (!mounted_ || !fs_ok_) return fallo("no hay tarjeta FAT montada");

  const std::string nombre = normalizar_nombre(nombre_in);
  if (nombre.empty()) return fallo("nombre no valido (formato 8.3)");
  // LOAD del monitor lee hasta 65535 bytes; PLOAD (v3.7.0) lleva archivos
  // enteros a la PSRAM de 4 MB.
  if (datos.size() > (4u << 20)) return fallo("archivo demasiado grande (max. 4 MB)");
  if (hay_carpeta(nombre)) return fallo("ya hay una carpeta con ese nombre");

  // Entrada: la del archivo del mismo nombre (se sustituye, como SAVE del
  // monitor) o la primera libre del raiz.
  uint32_t dir_sec = 0;
  uint8_t* e = buscar(nombre, &dir_sec);
  uint32_t viejo = e ? primer_cluster(e) : 0;
  if (!e) {
    for (uint32_t s : sectores_raiz()) {
      for (int i = 0; i < 16 && !e; i++) {
        uint8_t* p = img_.data() + (size_t)s * 512 + i * 32;
        if (p[0] == 0 || p[0] == 0xE5) {
          e = p;
          dir_sec = s;
        }
      }
      if (e) break;
    }
  }
  if (!e) return fallo("directorio raiz lleno");

  // Clusters: comprobar que caben antes de tocar nada (contando los del archivo
  // que se sustituye).
  const uint32_t bpc = spc_ * 512;
  const uint32_t n = (uint32_t)((datos.size() + bpc - 1) / bpc);
  std::vector<uint32_t> libres;
  const std::vector<uint32_t> antes = cadena(viejo);
  for (uint32_t c = 2; c < clusters_ && libres.size() < n; c++) {
    if (fat_get(c) == 0 || std::find(antes.begin(), antes.end(), c) != antes.end())
      libres.push_back(c);
  }
  if (libres.size() < n) return fallo("no cabe en la tarjeta");

  liberar(viejo);
  for (uint32_t k = 0; k < n; k++) {
    fat_set(libres[k], k + 1 < n ? libres[k + 1] : 0x0FFFFFFF);
    const size_t off = (size_t)cluster_to_sector(libres[k]) * 512;
    const size_t desde = (size_t)k * bpc;
    const size_t cuanto = std::min<size_t>(bpc, datos.size() - desde);
    std::memcpy(img_.data() + off, datos.data() + desde, cuanto);
    std::memset(img_.data() + off + cuanto, 0, bpc - cuanto);
    for (uint32_t i = 0; i < spc_; i++) flush_sector(cluster_to_sector(libres[k]) + i);
  }

  std::memset(e, 0, 32);
  std::memcpy(e, nombre.data(), 11);
  e[11] = 0x20;  // archivo
  const uint32_t c0 = n ? libres[0] : 0;
  put16(e + 26, (uint16_t)c0);
  put16(e + 20, (uint16_t)(c0 >> 16));
  put32(e + 28, (uint32_t)datos.size());
  const uint16_t fecha = (uint16_t)((46 << 9) | (1 << 5) | 1);  // 2026-01-01
  put16(e + 16, fecha);
  put16(e + 18, fecha);
  put16(e + 24, fecha);
  flush_sector(dir_sec);
  return true;
}

bool SdCardImpl::renombrar_archivo(const std::string& viejo_in,
                                   const std::string& nuevo_in,
                                   std::string* error) {
  auto fallo = [&](const char* msg) {
    if (error) *error = msg;
    return false;
  };
  if (!mounted_ || !fs_ok_) return fallo("no hay tarjeta FAT montada");
  const std::string viejo = normalizar_nombre(viejo_in);
  const std::string nuevo = normalizar_nombre(nuevo_in);
  if (viejo.empty() || nuevo.empty()) return fallo("nombre no valido");
  uint32_t sec = 0;
  uint8_t* e = buscar(viejo, &sec);
  if (!e) return fallo("no existe");
  if (nuevo != viejo && buscar(nuevo, nullptr)) return fallo("ya existe un archivo con ese nombre");
  if (hay_carpeta(nuevo)) return fallo("ya hay una carpeta con ese nombre");
  // Solo cambia el nombre; clusters y tamaño no.
  std::memcpy(e, nuevo.data(), 11);
  e[12] = 0;
  flush_sector(sec);
  return true;
}

bool SdCardImpl::borrar_archivo(const std::string& nombre_in, std::string* error) {
  auto fallo = [&](const char* msg) {
    if (error) *error = msg;
    return false;
  };
  if (!mounted_ || !fs_ok_) return fallo("no hay tarjeta FAT montada");
  const std::string nombre = normalizar_nombre(nombre_in);
  if (nombre.empty()) return fallo("nombre no valido");
  uint32_t sec = 0;
  uint8_t* e = buscar(nombre, &sec);
  if (!e) return fallo("no existe");
  e[0] = 0xE5;
  flush_sector(sec);
  liberar(primer_cluster(e));
  return true;
}

// ---------------------------------------------------------------------------
//  Protocolo SPI
// ---------------------------------------------------------------------------

uint8_t SdCardImpl::spi_byte(uint8_t mosi) {
  // --- Respuesta R1 pendiente (byte t1) y bytes extra de R7/R3 ---
  // Va PRIMERO: tras un comando (p.ej. CMD24) el host espera el R1 antes
  // de entrar en la fase de datos.
  if (r1_pending_) {
    r1_pending_ = false;
    if (r1_more_count_ == 0 && rpos_ < rbuf_.size()) reading_ = true;
    return r1_;
  }
  if (r1_more_count_ > 0) {
    uint8_t v = rbuf_[rpos_++];
    r1_more_count_--;
    if (r1_more_count_ == 0 && rpos_ < rbuf_.size()) reading_ = true;
    return v;
  }

  // --- Envío de un bloque de datos (CMD24/CMD25) ---
  if (writing_) {
    // Antes de los datos el host envía el token 0xFE.
    if (!token_seen_) {
      if (trace_bytes_) std::printf("SD> esperando token, MOSI=%02X\n", mosi);
      if (mosi == 0xFE) token_seen_ = true;
      return 0xFF;
    }
    rbuf_[wpos_++] = mosi;
    if (trace_bytes_ && wpos_ <= 2)
      std::printf("SD> dato[%zu]=%02X\n", wpos_ - 1, mosi);
    if (wpos_ == 512) {
      // Bloque completo: escribir la imagen. El driver envía después 2 bytes
      // de CRC y luego lee el data response, así que aquí solo se cierra el
      // bloque.
      if ((size_t)write_sector_ * 512 < img_.size()) {
        std::memcpy(img_.data() + (size_t)write_sector_ * 512, rbuf_.data(), 512);
        // Persistir inmediatamente: si el emulador termina de forma abrupta
        // no se pierde nada, y la imagen queda usable por sd_tool.py.
        flush_sector(write_sector_);
        if (trace_bytes_)
          std::printf("SD> sector %u escrito: %02X %02X %02X %02X ... %02X %02X\n",
                      write_sector_, rbuf_[0], rbuf_[1], rbuf_[2], rbuf_[3],
                      rbuf_[16], rbuf_[17]);
      }
      writing_ = false;
      token_seen_ = false;
      reading_ = false;
      rpos_ = 0;
      rbuf_.clear();
      write_crc_left_ = 2;      // los 2 bytes de CRC del host se ignoran
      data_resp_pending_ = true; // y después se entrega el data response
      return 0xFF;
    }
    return 0xFF;
  }

  // Bytes de CRC tras el bloque (el host los envía tras los datos).
  if (write_crc_left_ > 0) {
    write_crc_left_--;
    return 0xFF;
  }
  // Data response: (status & 0x1F) == 0x05 significa aceptado.
  if (data_resp_pending_) {
    data_resp_pending_ = false;
    write_busy_ = true;
    return 0x05;
  }
  // Busy: la tarjeta responde 0x00 mientras escribe y 0xFF al terminar.
  if (write_busy_) {
    if (mosi == 0xFF) {
      write_busy_ = false;
      return 0xFF; // escritura terminada
    }
    write_busy_ = false;
  }

  // --- Lectura de un bloque de datos ---
  if (reading_) {
    if (rpos_ < rbuf_.size()) return rbuf_[rpos_++];
    reading_ = false;
    return 0xFF;
  }

  // --- Recepción de comandos: 0x40|cmd + 4 bytes arg + CRC ---
  // IMPORTANTE: un comando sólo se reconoce cuando NO hay una lectura en
  // curso. Durante un bloque de datos hay bytes ASCII que coinciden con
  // 0x40-0x7F ('F', 'M', 'T'...) y no deben interpretarse como comandos.
  if (cmd_bytes_ == 0) {
    if ((mosi & 0xC0) == 0x40) { // byte de comando (01xxxxxx)
      cmd_ = (uint8_t)(mosi & 0x3F);
      arg_ = 0;
      cmd_bytes_ = 1;
    }
    return 0xFF;
  }

  if (cmd_bytes_ <= 4) { // bytes 1..4 = argumento (MSB primero)
    arg_ = (arg_ << 8) | mosi;
    cmd_bytes_++;
    return 0xFF;
  }

  // cmd_bytes_ == 5: byte de CRC -> ejecutar comando. La respuesta R1 sale
  // en el SIGUIENTE byte (t1), como en una tarjeta real.
  cmd_bytes_ = 0;
  prepare_command(cmd_, arg_);
  return 0xFF;
}

void SdCardImpl::prepare_command(uint8_t cmd, uint32_t arg) {
  if (cmd == 55) { // APP_CMD
    app_cmd_ = true;
    r1_pending_ = true;
    r1_ = 0x01;
    rbuf_.clear();
    rpos_ = 0;
    r1_more_count_ = 0;
    if (trace_) std::printf("SD< CMD55 (APP)\n");
    return;
  }

  bool is_acmd = app_cmd_;
  app_cmd_ = false;
  if (trace_)
    std::printf("SD< %s%u arg=%08X\n", is_acmd ? "ACMD" : "CMD", cmd, arg);

  rbuf_.clear();
  rpos_ = 0;
  r1_more_count_ = 0;
  // Al iniciar un comando nuevo se purga cualquier estado de transferencia
  // pendiente (data response, busy, lectura o escritura en curso).
  data_resp_pending_ = false;
  write_busy_ = false;
  reading_ = false;
  writing_ = false;
  token_seen_ = false;

  // Por defecto: R1 = 0x00 si inicializada, 0x01 si no.
  r1_ = initialized_ok_ ? 0x00 : 0x01;

  switch (cmd) {
    case 0: // GO_IDLE_STATE
      initialized_ok_ = false;
      sdhc_ = false;
      r1_ = 0x01;
      break;

    case 8: // SEND_IF_COND -> R7: R1 + 4 bytes de eco
      if (!mounted_) { r1_ = 0x05; break; }
      r1_ = 0x01;
      rbuf_.push_back(0x00);
      rbuf_.push_back(0x00);
      rbuf_.push_back((uint8_t)(arg >> 8));
      rbuf_.push_back((uint8_t)(arg & 0xFF));
      r1_more_count_ = 4;
      break;

    case 41: // ACMD41
      if (!is_acmd) { r1_ = 0x05; break; }
      if (arg & 0x40000000) sdhc_ = true;
      initialized_ok_ = true;
      r1_ = 0x00;
      break;

    case 58: // READ_OCR -> R3: R1 + 4 bytes OCR
      r1_ = initialized_ok_ ? 0x00 : 0x01;
      // OCR: bit 31 = encendida, bit 30 = CCS (SDHC), bits 23:15 = 2,7-3,6 V
      rbuf_.push_back((uint8_t)((initialized_ok_ ? 0x80 : 0x00) | (sdhc_ ? 0x40 : 0x00)));
      rbuf_.push_back(0xFF);
      rbuf_.push_back(0x80);
      rbuf_.push_back(0x00);
      r1_more_count_ = 4;
      break;

    case 16: // SET_BLOCKLEN
      r1_ = 0x00;
      break;

    case 9:  // SEND_CSD
    case 10: // SEND_CID
      r1_ = 0x00;
      rbuf_.push_back(0xFE); // token de datos
      for (int i = 0; i < 16; i++) rbuf_.push_back(0x00);
      rbuf_.push_back(0xFF);
      rbuf_.push_back(0xFF);
      break;

    case 17: // READ_SINGLE_BLOCK
    case 18: { // READ_MULTIPLE_BLOCK
      if (!initialized_ok_ || img_.empty()) { r1_ = 0x04; break; }
      uint32_t sector = sdhc_ ? arg : (arg / 512);
      if (((uint64_t)sector + 1) * 512 > img_.size()) { r1_ = 0x40; break; }
      r1_ = 0x00;
      // El driver descarta el primer byte tras el R1 (el token 0xFE) y lee los
      // 512 siguientes. No deben sobrar bytes: al segundo 512 se sale del modo
      // lectura.
      rbuf_.push_back(0xFE);
      const uint8_t* p = img_.data() + (size_t)sector * 512;
      rbuf_.insert(rbuf_.end(), p, p + 512);
      break;
    }

    case 24: // WRITE_BLOCK
    case 25: { // WRITE_MULTIPLE_BLOCK
      if (!initialized_ok_ || img_.empty()) { r1_ = 0x04; break; }
      write_sector_ = sdhc_ ? arg : (arg / 512);
      if (((uint64_t)write_sector_ + 1) * 512 > img_.size()) { r1_ = 0x40; break; }
      r1_ = 0x00;
      rbuf_.assign(512, 0xFF);
      wpos_ = 0;
      token_seen_ = false;
      // Purgar cualquier resto de una lectura anterior.
      reading_ = false;
      rpos_ = 0;
      r1_more_count_ = 0;
      writing_ = true;
      if (trace_bytes_) std::printf("SD> write sector %u iniciado\n", write_sector_);
      break;
    }

    default:
      break;
  }

  r1_pending_ = true;
}

uint8_t SdCardImpl::transfer(uint8_t mosi) {
  uint8_t miso = spi_byte(mosi);
  if (trace_bytes_) {
    static int n = 0;
    if (n < 3000) std::printf("  spi %4d: MOSI=%02X MISO=%02X\n", n, mosi, miso);
    n++;
  }
  return miso;
}
