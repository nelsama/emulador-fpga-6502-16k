#!/usr/bin/env python3
"""sd_tool.py - Gestiona imagenes de tarjeta SD del emulador (FAT16/FAT32).

Desde el monitor v3.0.0 la tarjeta usa FAT16 o FAT32, como un PC: la imagen es
un archivo de 512*N bytes con un MBR y la particion FAT (o la FAT sola, sin
MBR). Igual que el monitor, se usa la primera particion, solo el directorio
raiz y nombres 8.3, con archivos de hasta 65535 bytes.

Las imagenes MicroFS (monitor v2.9.x y anteriores) se pasan a FAT con
`convert`, que conserva los archivos.

Uso:
    python tools/sd_tool.py list    <imagen.img>
    python tools/sd_tool.py extract <imagen.img> <nombre> [salida]
    python tools/sd_tool.py inject  <imagen.img> <archivo> [nombre_en_sd]
    python tools/sd_tool.py delete  <imagen.img> <nombre>
    python tools/sd_tool.py format  <imagen.img> [tamano_mb]
    python tools/sd_tool.py info    <imagen.img>
    python tools/sd_tool.py convert <imagen.img> [salida.img]

Ejemplos:
    python tools/sd_tool.py list tarjeta.img
    python tools/sd_tool.py extract tarjeta.img JUEGO.BIN juego.bin
    python tools/sd_tool.py inject tarjeta.img demo.bin DEMO.BIN
    python tools/sd_tool.py convert tarjeta.img        (guarda tarjeta.img.microfs)
"""

import os
import struct
import sys

SECTOR = 512
MAX_SIZE = 0xFFFF   # el monitor maneja archivos de 16 bits
MONITOR_LS = 16     # mfs_list (y LS hasta el monitor v3.1.0) da los 16 primeros
DATE = (46 << 9) | (1 << 5) | 1  # 2026-01-01


def name83(name):
    """Nombre a 8.3 (11 bytes) como el emulador: con punto, el ultimo separa la
    extension y se recorta a 8+3; sin punto, lo que no cabe pasa a la
    extension (`ABCDEFGHBIN` es `ABCDEFGH.BIN`). None si no vale."""
    bad = '\\/*?"<>|:'
    if any(not (' ' < c < '\x7f') or c in bad for c in name.replace('.', '')):
        return None
    if '.' in name:
        i = name.rindex('.')
        base, ext = name[:i].replace('.', '')[:8], name[i + 1:][:3]
        raw = base.ljust(8) + ext.ljust(3)
    else:
        raw = name[:11].ljust(11)
    raw = raw.upper()
    return None if raw[0] == ' ' else raw.encode('ascii')


def visible(e):
    """Nombre como lo lista el monitor (respeta las minusculas de Windows)."""
    lo = lambda s, bit: s.lower() if e[12] & bit else s
    base = lo(bytes(e[0:8]).decode('latin1').rstrip(), 0x08)
    ext = lo(bytes(e[8:11]).decode('latin1').rstrip(), 0x10)
    if not ext:
        return base
    return base + ext if len(base) == 8 and len(ext) == 3 else base + '.' + ext


class Fat:
    def __init__(self, path):
        self.path = path
        self.data = bytearray(open(path, 'rb').read())
        self.ok = self._geometria()

    def save(self):
        with open(self.path, 'wb') as f:
            f.write(self.data)

    def sec(self, n):
        return self.data[n * SECTOR:(n + 1) * SECTOR]

    def _vbr(self, n):
        if (n + 1) * SECTOR > len(self.data):
            return False
        s = self.sec(n)
        return s[11:13] == b'\x00\x02' and s[0] in (0xEB, 0xE9)

    def _geometria(self):
        if len(self.data) < 1024:
            return False
        part = 0
        if not self._vbr(0):
            if self.data[0x1C2] == 0:
                return False
            part = struct.unpack_from('<I', self.data, 0x1C6)[0]
            if not self._vbr(part):
                return False
        b = self.sec(part)
        self.part = part
        self.spc = b[13]
        if self.spc == 0 or self.spc & (self.spc - 1) or b[16] == 0:
            return False
        rsvd, self.nfats, rootent, tot16 = struct.unpack_from('<HBHH', b, 14)
        fsz16 = struct.unpack_from('<H', b, 22)[0]
        self.fat32 = fsz16 == 0
        self.fatsz = struct.unpack_from('<I', b, 36)[0] if self.fat32 else fsz16
        self.fatl = part + rsvd
        self.rootsecs = 0 if self.fat32 else rootent // 16
        self.rootl = self.fatl + self.nfats * self.fatsz
        self.datal = self.rootl + self.rootsecs
        self.rootcl = struct.unpack_from('<I', b, 44)[0] if self.fat32 else 0
        tot = tot16 or struct.unpack_from('<I', b, 32)[0]
        if part + tot < self.datal:
            return False
        self.ncl = (part + tot - self.datal) // self.spc + 2
        self.ncl = min(self.ncl, (len(self.data) // SECTOR - self.datal) // self.spc + 2)
        return self.fat32 or self.ncl >= 4087

    # -- FAT -------------------------------------------------------------
    def fat(self, c):
        o = self.fatl * SECTOR + c * (4 if self.fat32 else 2)
        if self.fat32:
            return struct.unpack_from('<I', self.data, o)[0] & 0x0FFFFFFF
        return struct.unpack_from('<H', self.data, o)[0]

    def setfat(self, c, v):
        for k in range(self.nfats):
            o = (self.fatl + k * self.fatsz) * SECTOR + c * (4 if self.fat32 else 2)
            if self.fat32:
                old = struct.unpack_from('<I', self.data, o)[0]
                struct.pack_into('<I', self.data, o, (old & 0xF0000000) | (v & 0x0FFFFFFF))
            else:
                struct.pack_into('<H', self.data, o, v & 0xFFFF)

    def chain(self, c):
        out = []
        while 2 <= c < self.ncl and len(out) < self.ncl:
            out.append(c)
            c = self.fat(c)
        return out

    def c2l(self, c):
        return self.datal + (c - 2) * self.spc

    def free_clusters(self):
        return [c for c in range(2, self.ncl) if self.fat(c) == 0]

    # -- directorio raiz -------------------------------------------------
    def root_sectors(self):
        if not self.fat32:
            return list(range(self.rootl, self.rootl + self.rootsecs))
        return [self.c2l(c) + i for c in self.chain(self.rootcl) for i in range(self.spc)]

    def entries(self):
        """(offset en la imagen, entrada) de los archivos visibles."""
        for s in self.root_sectors():
            for i in range(16):
                o = s * SECTOR + i * 32
                e = self.data[o:o + 32]
                if e[0] == 0:
                    return
                if e[0] == 0xE5 or e[11] & 0x1E:
                    continue
                yield o, e

    def first(self, e):
        c = struct.unpack_from('<H', e, 26)[0]
        return c | ((struct.unpack_from('<H', e, 20)[0] << 16) if self.fat32 else 0)

    def size(self, e):
        return min(struct.unpack_from('<I', e, 28)[0], MAX_SIZE)

    def find(self, name):
        raw = name83(name)
        for o, e in self.entries():
            if raw and bytes(e[:11]) == raw:
                return o, e
        return None, None

    def read(self, e):
        d = b''.join(bytes(self.sec(self.c2l(c) + i))
                     for c in self.chain(self.first(e)) for i in range(self.spc))
        return d[:self.size(e)]

    def is_dir(self, raw):
        """True si el raiz tiene una carpeta visible con el nombre 8.3 raw (las
        carpetas las crea el monitor v3.1.0 o el PC; esta herramienta solo
        maneja los archivos del raiz)."""
        for s in self.root_sectors():
            for i in range(16):
                o = s * SECTOR + i * 32
                e = self.data[o:o + 32]
                if e[0] == 0:
                    return False
                if e[0] != 0xE5 and e[11] & 0x1E == 0x10 and bytes(e[:11]) == raw:
                    return True
        return False

    def free_slot(self):
        for s in self.root_sectors():
            for i in range(16):
                o = s * SECTOR + i * 32
                if self.data[o] in (0, 0xE5):
                    return o
        return None

    def delete(self, name):
        o, e = self.find(name)
        if o is None:
            return False
        for c in self.chain(self.first(e)):
            self.setfat(c, 0)
        self.data[o] = 0xE5
        return True

    def inject(self, name, payload):
        """Añade o sustituye un archivo. Devuelve el nombre con el que lo lista
        el monitor."""
        raw = name83(name)
        if raw is None:
            raise ValueError('nombre no valido (formato 8.3)')
        if self.is_dir(raw):
            raise ValueError('ya hay una carpeta con ese nombre')
        if len(payload) > MAX_SIZE:
            raise ValueError('archivo demasiado grande (max. 65535 bytes)')
        o, e = self.find(name)
        old = self.chain(self.first(e)) if e is not None else []
        if o is None:
            o = self.free_slot()
            if o is None:
                raise ValueError('directorio raiz lleno')
        bpc = self.spc * SECTOR
        n = -(-len(payload) // bpc)
        libres = sorted(set(self.free_clusters()) | set(old))[:n]
        if len(libres) < n:
            raise ValueError('no cabe en la tarjeta')
        for c in old:
            self.setfat(c, 0)
        for k, c in enumerate(libres):
            self.setfat(c, libres[k + 1] if k + 1 < n else 0x0FFFFFFF)
            a = self.c2l(c) * SECTOR
            self.data[a:a + bpc] = payload[k * bpc:(k + 1) * bpc].ljust(bpc, b'\0')
        ent = bytearray(32)
        ent[:11] = raw
        ent[11] = 0x20
        c0 = libres[0] if n else 0
        struct.pack_into('<H', ent, 26, c0 & 0xFFFF)
        struct.pack_into('<H', ent, 20, c0 >> 16)
        struct.pack_into('<I', ent, 28, len(payload))
        for off in (16, 18, 24):
            struct.pack_into('<H', ent, off, DATE)
        self.data[o:o + 32] = ent
        return visible(ent)


def new_image(size_mb):
    """MBR + particion FAT16 en el sector 2048 (lo mismo que crea el emulador)."""
    total_img = size_mb * 2048
    part = 2048
    total = total_img - part
    spc = 1
    while total // spc >= 65525 and spc < 64:
        spc *= 2
    fatsz = 1
    while fatsz * 256 < (total - 1 - 2 * fatsz - 32) // spc + 2:
        fatsz += 1
    d = bytearray(total_img * SECTOR)
    d[0x1BE:0x1C6] = bytes([0, 0xFE, 0xFF, 0xFF, 0x06, 0xFE, 0xFF, 0xFF])
    struct.pack_into('<II', d, 0x1C6, part, total)
    d[510:512] = b'\x55\xAA'
    b = bytearray(SECTOR)
    b[0:11] = b'\xEB\x3C\x90MSWIN4.1'
    struct.pack_into('<HBHBHHBHHHII', b, 11, 512, spc, 1, 2, 512, total if total < 65536 else 0,
                     0xF8, fatsz, 63, 255, part, 0 if total < 65536 else total)
    b[36] = 0x80
    b[38] = 0x29
    b[39:62] = b'6502NO NAME    FAT16   '
    b[510:512] = b'\x55\xAA'
    d[part * SECTOR:(part + 1) * SECTOR] = b
    for k in range(2):
        struct.pack_into('<HH', d, (part + 1 + k * fatsz) * SECTOR, 0xFFF8, 0xFFFF)
    return d


def microfs_files(data):
    """Archivos de una imagen MicroFS: [(nombre, datos)], o None si no lo es."""
    if data[0:2] != b'FM':
        return None
    out = []
    for i in range(16):
        e = data[16 + i * 32:16 + i * 32 + 32]
        if len(e) < 18 or e[0] == 0:
            continue
        name = bytes(e[:12]).split(b'\0')[0].decode('latin1')
        start, size = struct.unpack_from('<HH', e, 12)
        out.append((name, bytes(data[start * SECTOR:start * SECTOR + size])))
    return out


def abrir(path):
    fs = Fat(path)
    if not fs.ok:
        if fs.data[0:2] == b'FM':
            print('%s es MicroFS (monitor v2.9.x). Pasarla a FAT con:' % path)
            print('    python tools/sd_tool.py convert %s' % path)
        else:
            print('%s no tiene FAT16/FAT32 (crear una con format)' % path)
        sys.exit(1)
    return fs


def cmd_list(path):
    fs = abrir(path)
    files = list(fs.entries())
    print('%s: %s, %d archivos' % (path, 'FAT32' if fs.fat32 else 'FAT16', len(files)))
    if not files:
        print('  (vacio)')
    for k, (o, e) in enumerate(files):
        mark = '' if k < MONITOR_LS else '   (fuera de mfs_list; LS lo muestra desde v3.2.0)'
        print('  %-12s %6d bytes%s' % (visible(e), fs.size(e), mark))
    print('Libre: %d bytes' % (len(fs.free_clusters()) * fs.spc * SECTOR))
    return 0


def cmd_extract(path, name, out):
    fs = abrir(path)
    o, e = fs.find(name)
    if o is None:
        print("ERROR: no existe '%s'" % name)
        return 1
    out = out or visible(e).lower()
    with open(out, 'wb') as f:
        f.write(fs.read(e))
    print('OK: %s -> %s (%d bytes)' % (visible(e), out, fs.size(e)))
    return 0


def cmd_inject(path, src, name=None):
    fs = abrir(path)
    payload = open(src, 'rb').read()
    try:
        real = fs.inject(name or os.path.basename(src), payload)
    except ValueError as x:
        print('ERROR: %s' % x)
        return 1
    fs.save()
    print('OK: %s (%d bytes)' % (real, len(payload)))
    return 0


def cmd_delete(path, name):
    fs = abrir(path)
    if not fs.delete(name):
        print("ERROR: no existe '%s'" % name)
        return 1
    fs.save()
    print("OK: '%s' eliminado" % name.upper())
    return 0


def cmd_format(path, size_mb=16):
    if size_mb < 4:
        # La particion empieza en 1 MB y una FAT16 necesita 4085 clusters.
        print('AVISO: %d MB es poco para FAT16; se crea de 4 MB' % size_mb)
        size_mb = 4
    if os.path.exists(path):
        print('AVISO: sobrescribiendo %s' % path)
    with open(path, 'wb') as f:
        f.write(new_image(size_mb))
    print('OK: imagen FAT16 de %d MB (MBR + particion en el sector 2048)' % size_mb)
    return 0


def cmd_info(path):
    fs = Fat(path)
    print('Archivo : %s (%d MB, %d sectores)' % (path, len(fs.data) // (1024 * 1024), len(fs.data) // SECTOR))
    if not fs.ok:
        print('Formato : %s' % ('MicroFS (usar convert)' if fs.data[0:2] == b'FM' else 'sin FAT'))
        return 1
    print('Formato : %s, particion en el sector %d' % ('FAT32' if fs.fat32 else 'FAT16', fs.part))
    print('Clusters: %d de %d sectores; %d FAT de %d sectores' % (fs.ncl - 2, fs.spc, fs.nfats, fs.fatsz))
    print('Archivos: %d; libre: %d bytes' % (len(list(fs.entries())), len(fs.free_clusters()) * fs.spc * SECTOR))
    return 0


def cmd_convert(path, out=None):
    data = open(path, 'rb').read()
    files = microfs_files(data)
    if files is None:
        print('ERROR: %s no es MicroFS' % path)
        return 1
    size_mb = max(16, -(-len(data) // (1024 * 1024)))
    if out is None:
        backup = path + '.microfs'
        os.replace(path, backup)
        print('Original guardada en %s' % backup)
        out = path
    with open(out, 'wb') as f:
        f.write(new_image(size_mb))
    fs = Fat(out)
    for name, payload in files:
        try:
            print('  %-12s %6d bytes -> %s' % (name, len(payload), fs.inject(name, payload)))
        except ValueError as x:
            print('  %-12s NO: %s' % (name, x))
    fs.save()
    print('OK: %s es FAT16 de %d MB con %d archivos' % (out, size_mb, len(files)))
    return 0


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 1
    cmd, path = argv[1], argv[2]
    rest = argv[3:]
    if not os.path.exists(path) and cmd != 'format':
        print('ERROR: no existe %s' % path)
        return 1
    if cmd == 'list':
        return cmd_list(path)
    if cmd == 'extract' and rest:
        return cmd_extract(path, rest[0], rest[1] if len(rest) > 1 else None)
    if cmd == 'inject' and rest:
        return cmd_inject(path, rest[0], rest[1] if len(rest) > 1 else None)
    if cmd == 'delete' and rest:
        return cmd_delete(path, rest[0])
    if cmd == 'format':
        return cmd_format(path, int(rest[0]) if rest else 16)
    if cmd == 'info':
        return cmd_info(path)
    if cmd == 'convert':
        return cmd_convert(path, rest[0] if rest else None)
    print('Comando desconocido o incompleto: %s' % cmd)
    print(__doc__)
    return 1


if __name__ == '__main__':
    sys.exit(main(sys.argv))
