#!/usr/bin/env python3
"""Lista e extrai os arquivos do DATA.CVM da SUA cópia de Naruto Shippuden: Ultimate Ninja 5 (PAL).

O índice do DATA.CVM é embaralhado (CRI ROFS), mas cada arquivo dentro dele é um
gzip que guarda o nome original. Este script procura esses gzips, confere cada
um (CRC do próprio gzip) e lista ou extrai os arquivos já descompactados.

Uso:
  python kit-mods/cvm.py listar  dump_iso/SEU.iso [--filtro "1nrw*"]
  python kit-mods/cvm.py extrair dump_iso/SEU.iso kit-mods/extraido [--filtro "*nrw*"]

Nada é enviado para lugar nenhum. A pasta de saída fica fora do Git (.gitignore):
os arquivos extraídos são do jogo e não podem ser publicados.
"""
import argparse, fnmatch, json, os, struct, sys, zlib

SECTOR = 2048


def iso_files(f):
    """Arquivos do ISO9660 do disco: {caminho: (lba, tamanho)}."""
    def read(lba, count=1):
        f.seek(lba * SECTOR)
        return f.read(SECTOR * count)
    pvd = read(16)
    if pvd[1:6] != b'CD001':
        sys.exit('Isso não parece uma ISO de PS2 (falta o descritor ISO9660).')
    files = {}

    def walk(lba, size, path):
        data = read(lba, (size + SECTOR - 1) // SECTOR)
        i = 0
        while i < len(data):
            length = data[i]
            if length == 0:
                i = (i // SECTOR + 1) * SECTOR
                continue
            rec = data[i:i + length]
            elba, esize = struct.unpack_from('<I', rec, 2)[0], struct.unpack_from('<I', rec, 10)[0]
            name = rec[33:33 + rec[32]]
            if name not in (b'\0', b'\1'):
                n = name.decode('latin1').split(';')[0]
                if rec[25] & 2:
                    walk(elba, esize, path + n + '/')
                else:
                    files[path + n] = (elba, esize)
            i += length

    root = pvd[156:190]
    walk(struct.unpack_from('<I', root, 2)[0], struct.unpack_from('<I', root, 10)[0], '/')
    return files


def scan(iso):
    """Gera (nome, deslocamento no CVM, tamanho compactado, dados) de cada arquivo."""
    with open(iso, 'rb') as f:
        files = iso_files(f)
        if '/DATA/DATA.CVM' not in files:
            sys.exit('DATA/DATA.CVM não encontrado: esta ISO é mesmo o UN5 europeu (SLES-55605)?')
        lba, size = files['/DATA/DATA.CVM']
        f.seek(lba * SECTOR)
        data = f.read(size)
    view = memoryview(data)
    pos = data.find(b'\x1f\x8b\x08')
    while pos >= 0:
        flags = data[pos + 3]
        found = None
        if flags & 8:  # FNAME: o gzip guarda o nome original
            d = zlib.decompressobj(31)
            parts, at = [], pos
            try:
                while not d.eof and at < len(data):
                    parts.append(d.decompress(view[at:at + (1 << 20)]))
                    at += 1 << 20
                if d.eof:
                    used = at - pos - len(d.unused_data)
                    p = pos + 10
                    if flags & 4:
                        p += 2 + struct.unpack_from('<H', data, p)[0]
                    name = data[p:data.index(b'\0', p)].decode('latin1')
                    found = (name, pos, used, b''.join(parts))
            except zlib.error:
                pass
        if found:
            yield found
            pos = data.find(b'\x1f\x8b\x08', pos + found[2])
        else:
            pos = data.find(b'\x1f\x8b\x08', pos + 1)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('acao', choices=['listar', 'extrair'])
    ap.add_argument('iso')
    ap.add_argument('saida', nargs='?', help='pasta de saída (extrair)')
    ap.add_argument('--filtro', default='*', help='padrão de nome, ex.: "*nrw*" ou "1???cutin*"')
    ap.add_argument('--json', action='store_true', help='listar em JSON')
    a = ap.parse_args()
    if a.acao == 'extrair' and not a.saida:
        ap.error('extrair precisa da pasta de saída')
    rows = []
    written = set()
    for name, off, csize, out in scan(a.iso):
        if not fnmatch.fnmatch(name, a.filtro):
            continue
        kind = 'CCS' if out[:4] == b'\x01\x00\xcc\xcc' else out[:4].hex()
        rows.append({'nome': name, 'deslocamento': off, 'compactado': csize, 'tamanho': len(out), 'tipo': kind})
        if a.acao == 'extrair':
            os.makedirs(a.saida, exist_ok=True)
            dest = os.path.join(a.saida, os.path.basename(name).replace('.tmp', '.ccs'))
            if dest in written:  # o mesmo nome aparece mais de uma vez no CVM
                dest = dest[:-4] + f'__{off:x}.ccs'
            written.add(dest)
            with open(dest, 'wb') as o:
                o.write(out)
    if a.json:
        json.dump(rows, sys.stdout, ensure_ascii=False, indent=1)
    else:
        for r in rows:
            print(f"{r['nome']:<28} {r['tamanho']:>10} {r['tipo']}")
        print(f'{len(rows)} arquivo(s)', file=sys.stderr)


if __name__ == '__main__':
    main()
