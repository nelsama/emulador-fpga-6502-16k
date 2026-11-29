#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "spi_sd.h"

// Tarjeta SD emulada por SPI (SD v2.0, compatible SDHC y SDSC), con soporte
// del protocolo de comandos que usa el monitor (CMD0, CMD8, CMD55, ACMD41,
// CMD58, CMD17/18 lectura, CMD24/25 escritura) y el sistema de archivos del
// monitor v3.0.0: FAT16/FAT32, primera particion, solo el directorio raiz.
//
// El estado de la tarjeta se guarda en una imagen en memoria; `save()` la
// vuelca a disco para que los cambios persistan.
class SdCardImpl : public SdCard {
public:
  SdCardImpl() = default;
  ~SdCardImpl() override;

  // Crea una imagen nueva vacía (MBR + FAT16, tamaño indicado en MB). Si el
  // archivo ya existe, se carga en su lugar.
  bool open(const std::string& path, uint32_t size_mb = 16);

  // Vuelca la imagen a disco.
  bool save();

  // Escribe un único sector en disco (persistencia incremental).
  void flush_sector(uint32_t sector);

  // --- Gestión de archivos en caliente (FAT, directorio raíz) -----------
  //
  // Permiten añadir, listar y borrar archivos de la imagen sin reiniciar el
  // emulador. El monitor guarda en caché un sector y la lista de archivos, así
  // que tras un cambio hay que remontar la tarjeta (`sd` por el UART).
  //
  // Todos devuelven false si la imagen no tiene FAT, y `agregar` si el nombre
  // no es válido, el raíz está lleno o no cabe en la imagen.
  struct Entrada {
    std::string nombre;
    uint32_t sector = 0;     // primer sector del archivo (0 si está vacío)
    uint32_t bytes = 0;      // como mucho 65535, como lo ve el monitor
    uint32_t sectores = 0;   // sectores de sus clusters
  };

  // El monitor lista los 16 primeros archivos del raíz (los demás se pueden
  // abrir con LOAD, pero no salen en LS).
  static constexpr int MAX_ENTRADAS = 16;

  bool agregar_archivo(const std::string& nombre, const std::vector<uint8_t>& datos,
                       std::string* error = nullptr);
  bool borrar_archivo(const std::string& nombre, std::string* error = nullptr);
  // Cambia el nombre de un archivo (no mueve sus clusters).
  bool renombrar_archivo(const std::string& viejo, const std::string& nuevo,
                         std::string* error = nullptr);
  std::vector<Entrada> listar_archivos() const;
  // Nombre con el que lo lista el monitor para un nombre pedido (un 8+3 se lista
  // sin punto: `MIPRUEBA.BIN` es `MIPRUEBABIN`). Devuelve `pedido` si no existe.
  std::string resolver_nombre(const std::string& pedido) const;
  // Lee el contenido de un archivo de la imagen (para verificarlo por HTTP).
  // Devuelve false si no está montada o el archivo no existe.
  bool leer_archivo(const std::string& nombre, std::vector<uint8_t>* datos,
                    std::string* error = nullptr) const;
  // Espacio libre en bytes (clusters libres).
  uint32_t espacio_libre() const;
  bool montada() const { return mounted_; }

  // Interfaz SPI: recibe MOSI y devuelve MISO.
  uint8_t transfer(uint8_t mosi) override;

  // CS desactivado: se abandona cualquier transferencia en curso.
  void deselect() override {
    cmd_bytes_ = 0;
    reading_ = false;
    writing_ = false;
    r1_pending_ = false;
    r1_more_count_ = 0;
    data_resp_pending_ = false;
    token_seen_ = false;
    write_busy_ = false;
    write_crc_left_ = 0;
    rbuf_.clear();
    rpos_ = 0;
  }

private:
  // Protocolo SPI
  uint8_t spi_byte(uint8_t mosi);
  void prepare_command(uint8_t cmd, uint32_t arg);

  // FAT
  void format(uint32_t size_mb);
  bool mount();
  bool leer_geometria();
  uint32_t cluster_to_sector(uint32_t cluster) const { return data_start_ + (cluster - 2) * spc_; }
  uint32_t fat_get(uint32_t c) const;
  void fat_set(uint32_t c, uint32_t v);      // en todas las FAT, y al disco
  bool cluster_valido(uint32_t c) const;
  std::vector<uint32_t> cadena(uint32_t c) const;
  std::vector<uint32_t> sectores_raiz() const;
  uint8_t* buscar(const std::string& nombre83, uint32_t* sector);
  bool hay_carpeta(const std::string& nombre83) const;
  uint32_t primer_cluster(const uint8_t* e) const;
  void liberar(uint32_t c);

  // Imagen
  std::vector<uint8_t> img_;
  std::string path_;
  bool dirty_ = false;
  bool mounted_ = false;
  // Fichero abierto en modo escritura. Se mantiene abierto: abrir y cerrar en
  // cada sector escrito bloqueba el hilo de emulación varios ms y cortaba el
  // audio.
  void* file_ = nullptr;

  // Estado del protocolo
  int cmd_bytes_ = 0;      // 0=esperando comando, 1..4=argumento, 5=CRC
  uint8_t cmd_ = 0;
  uint32_t arg_ = 0;
  bool app_cmd_ = false;   // tras CMD55, el siguiente comando es ACMD
  bool sdhc_ = false;      // tarjeta de alta capacidad (bloques de 512 B)
  bool initialized_ok_ = false;
  bool r1_pending_ = false;   // hay un R1 que entregar en el próximo byte
  uint8_t r1_ = 0xFF;
  int r1_more_count_ = 0;     // bytes extra de R7/R3 tras el R1
  bool trace_ = false;
  bool trace_bytes_ = false;
  std::vector<uint8_t> rbuf_;
  size_t rpos_ = 0;
  bool reading_ = false;
  bool writing_ = false;
  bool token_seen_ = false; // se recibió el token 0xFE de un bloque a escribir
  bool data_resp_pending_ = false; // data response 0x05 en el próximo byte
  bool write_busy_ = false;
  int write_crc_left_ = 0;        // bytes de CRC tras el bloque de escritura
  uint32_t write_sector_ = 0;
  size_t wpos_ = 0;

  // Geometría FAT
  bool fs_ok_ = false;          // la imagen tiene FAT16/FAT32
  bool fat32_ = false;
  uint32_t sectors_ = 0;
  uint32_t spc_ = 1;            // sectores por cluster
  uint32_t num_fats_ = 2;
  uint32_t fat_start_ = 0;      // primer sector de la FAT
  uint32_t fat_size_ = 0;       // sectores por FAT
  uint32_t root_start_ = 0;     // FAT16: primer sector del raíz
  uint32_t root_dir_sectors_ = 0;
  uint32_t root_cluster_ = 0;   // FAT32: cluster del raíz
  uint32_t data_start_ = 0;     // primer sector del cluster 2
  uint32_t clusters_ = 0;       // último cluster válido + 1
};
