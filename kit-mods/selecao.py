#!/usr/bin/env python3
"""Retrato da tela de seleção para personagens novos (o quadro grande que aparece ao escolher).

O jogo guarda os retratos em charsel1.ccs: 10 texturas de 512x512 (TEX_purecharsel01..10, 8 bits
com paleta própria), cada uma com até 9 retratos de 168x168. A tabela 0x5DBB20 do executável diz,
por personagem (12 bytes: textura, x, y, largura, altura), onde está o dele; um personagem novo
aponta para o retrato do Naruto (textura 0, canto 0,0), por isso aparecia o Naruto clássico.

Este script lê o SEU charsel1.ccs do UN5 PAL e acrescenta uma textura nova (TEX_purecharsel11,
com paleta própria) com até 9 retratos, e grava:
  - <saida>/charsel1.ccs : o arquivo como fica no disco (gzip), servido pela pasta mods;
  - <saida>/selecao.patch: as entradas da tabela 0x5DBB20 dos personagens novos.

Cada retrato vem de:
  --custom ISO_DA_CUSTOM ID_NA_CUSTOM:ID_NOVO   (o retrato do personagem na custom), ou
  --png ARQUIVO.png:ID_NOVO                     (uma imagem sua, de preferência 168x168 com transparência;
                                                 não precisa do Pillow).

Uso:
  python kit-mods/selecao.py PAL.iso|DATA.CVM motor-un5/mods --custom dump_iso_custom/CUSTOM.iso 121:20
  python kit-mods/selecao.py PAL.iso motor-un5/mods --png meu_retrato.png:20

Nada do jogo fica neste script: tudo sai dos seus arquivos e vai para pastas fora do Git.
"""
import argparse, mmap, os, struct, sys, zlib

CELL = 168
TABLE = 0x5DBB20          # executável do UN5 PAL (e da custom, para os personagens até 95)
CUSTOM_TABLE = 0x958AA0   # MOD.BIN da custom (carregado em 0x940000): a mesma tabela, com os números novos
TEXT, HDR = 0x100000, 0x180


def gz_member(path, name):
    """Um arquivo do DATA.CVM (dentro da ISO ou solto) pelo nome guardado no gzip."""
    with open(path, 'rb') as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as m:
        key = name.encode() + b'\0'
        pos = m.find(key)
        while pos >= 0:
            st = m.rfind(b'\x1f\x8b\x08', max(0, pos - 64), pos)
            if st >= 0:
                try:
                    d = zlib.decompressobj(31)
                    return d.decompress(m[st:st + (16 << 20)])
                except zlib.error:
                    pass
            pos = m.find(key, pos + 1)
    sys.exit(f'{name} não achado em {path}')


def iso_file(path, want):
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from cvm import iso_files, SECTOR
    with open(path, 'rb') as f:
        files = iso_files(f)
        for p, (lba, size) in files.items():
            if p.upper().endswith('/' + want.upper()):
                f.seek(lba * SECTOR)
                return f.read(size)
    return None


def sections(d, tag):
    out = {}
    p = d.find(struct.pack('<I', tag))
    while p >= 0:
        if p % 4 == 0:
            n, i = struct.unpack_from('<II', d, p + 4)
            out[i] = (p, n)
        p = d.find(struct.pack('<I', tag), p + 1)
    return out


def texture(d, tid):
    """(paleta RGBA de 256, índices 512x512 de cima para baixo) de uma textura do charsel."""
    T, C = sections(d, 0xCCCC0300), sections(d, 0xCCCC0400)
    p, n = T[tid]
    cid = struct.unpack_from('<I', d, p + 12)[0]
    w, h = 1 << d[p + 8 + 16], 1 << d[p + 8 + 17]
    pix = d[p + 8 + 28:p + 8 + 28 + w * h]
    cp, _ = C[cid]
    cnt = struct.unpack_from('<I', d, cp + 8 + 16)[0]
    pal = [d[cp + 8 + 20 + 4 * i:cp + 8 + 24 + 4 * i] for i in range(cnt)]
    rows = [pix[(h - 1 - y) * w:(h - y) * w] for y in range(h)]  # guardada de baixo para cima
    return pal, rows, w, h


def names(d):
    p = d.find(struct.pack('<I', 0xCCCC0002))
    words, nf, no = struct.unpack_from('<III', d, p + 4)
    objs = []
    for i in range(no):
        o = p + 16 + 32 * nf + 32 * i
        objs.append(d[o:o + 30].split(b'\0')[0].decode('latin1'))
    return p, words, nf, no, objs


def cell_rgba(pal, rows, x, y):
    out = []
    for yy in range(y, y + CELL):
        r = rows[yy]
        out.append([bytes(pal[i]) for i in r[x:x + CELL]])
    return out


def read_png(path):
    """PNG em linhas RGBA (alfa do PS2: 0x80 = opaco), sem precisar do Pillow: 8 bits por canal,
    sem entrelaçamento (cinza, RGB, paleta, cinza+alfa ou RGBA). Outro tamanho é ajustado para 168x168."""
    d = open(path, 'rb').read()
    if d[:8] != b'\x89PNG\r\n\x1a\n':
        sys.exit(f'{path} não é PNG')
    p, idat, plte, trns = 8, b'', None, None
    while p < len(d):
        n, kind = struct.unpack_from('>I4s', d, p)
        body = d[p + 8:p + 8 + n]
        if kind == b'IHDR':
            w, h, depth, ctype, _, _, inter = struct.unpack('>IIBBBBB', body)
        elif kind == b'PLTE':
            plte = [body[i:i + 3] for i in range(0, len(body), 3)]
        elif kind == b'tRNS':
            trns = body
        elif kind == b'IDAT':
            idat += body
        p += 12 + n
    if depth != 8 or inter:
        sys.exit(f'{path}: use PNG de 8 bits por canal, sem entrelaçamento')
    ch = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    raw = zlib.decompress(idat)
    stride = w * ch
    rows, prev, o = [], bytearray(stride), 0
    for _ in range(h):
        f = raw[o]; line = bytearray(raw[o + 1:o + 1 + stride]); o += 1 + stride
        for i in range(stride):
            a = line[i - ch] if i >= ch else 0
            b = prev[i]
            c = prev[i - ch] if i >= ch else 0
            if f == 1: line[i] = (line[i] + a) & 255
            elif f == 2: line[i] = (line[i] + b) & 255
            elif f == 3: line[i] = (line[i] + (a + b) // 2) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(bytes(line)); prev = line

    def px(x, y):
        r = rows[y]
        if ctype == 6: return tuple(r[4 * x:4 * x + 4])
        if ctype == 2: return tuple(r[3 * x:3 * x + 3]) + (255,)
        if ctype == 0: return (r[x],) * 3 + (255,)
        if ctype == 4: return (r[2 * x],) * 3 + (r[2 * x + 1],)
        c = plte[r[x]]
        return tuple(c) + ((trns[r[x]] if trns and r[x] < len(trns) else 255),)
    out = []
    for y in range(CELL):
        sy = y * h // CELL
        out.append([bytes(px(x * w // CELL, sy)[:3]) + bytes(((px(x * w // CELL, sy)[3] + 1) // 2,)) for x in range(CELL)])
    return out


def reduce_colors(cells_list):
    """Mais de 255 cores: as 255 mais usadas (em 5 bits por canal) e o resto pela mais parecida."""
    import collections
    q = lambda c: (c[0] >> 3, c[1] >> 3, c[2] >> 3)
    cnt = collections.Counter(q(c) for cells in cells_list for row in cells for c in row if c[3])
    top = [k for k, _ in cnt.most_common(255)]
    pal = [bytes(((r << 3) | 4, (g << 3) | 4, (b << 3) | 4, 0x80)) for r, g, b in top]
    cache = {}

    def near(c):
        k = q(c)
        if k not in cache:
            cache[k] = min(range(len(top)), key=lambda i: (top[i][0] - k[0]) ** 2 + (top[i][1] - k[1]) ** 2 + (top[i][2] - k[2]) ** 2)
        return cache[k]
    return pal, near


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('pal', help='a ISO do seu UN5 PAL (ou o DATA.CVM dele)')
    ap.add_argument('saida', help='pasta de mods (motor-un5/mods)')
    ap.add_argument('--custom', nargs='+', metavar='ARG',
                    help='ISO da custom seguida de pares ID_CUSTOM:ID_NOVO (ex.: CUSTOM.iso 121:20)')
    ap.add_argument('--png', nargs='+', default=[], metavar='ARQ:ID', help='imagem 168x168 para o personagem ID')
    A = ap.parse_args()

    base = gz_member(A.pal, 'charsel1.tmp')
    portraits = []  # (id novo, linhas RGBA)
    if A.custom:
        iso, pairs = A.custom[0], A.custom[1:]
        cus = gz_member(iso, 'charsel1.tmp')
        mod = iso_file(iso, 'MOD.BIN')
        cnf = iso_file(iso, 'SYSTEM.CNF').decode('latin1')
        boot = cnf.split('cdrom0:\\')[1].split(';')[0]
        elf = iso_file(iso, boot)
        _, _, _, _, cobjs = names(cus)
        for pr in pairs:
            cid, nid = (int(x, 0) for x in pr.split(':'))
            if cid < 96:
                atl, x, y = struct.unpack_from('<Ihh', elf, TABLE - TEXT + HDR + 12 * cid)
            elif mod:
                atl, x, y = struct.unpack_from('<Ihh', mod, CUSTOM_TABLE - 0x940000 + 12 * cid)
            else:
                sys.exit('A custom não tem MOD.BIN: não sei onde está o retrato do ' + str(cid))
            tid = cobjs.index('TEX_purecharsel%02d' % (atl + 1))
            pal, rows, _, _ = texture(cus, tid)
            portraits.append((nid, cell_rgba(pal, rows, x, y)))
            print(f'retrato do {cid} da custom (textura {atl + 1}, {x},{y}) -> personagem {nid}')
    for pr in A.png:
        f, nid = pr.rsplit(':', 1)
        portraits.append((int(nid, 0), read_png(f)))
        print(f'retrato de {f} -> personagem {int(nid, 0)}')
    if not portraits:
        sys.exit('Nenhum retrato pedido (--custom ou --png).')
    if len(portraits) > 9:
        sys.exit('Cabem 9 retratos na textura nova.')

    # paleta: cor 0 transparente; as cores dos retratos, e se passar de 256 as mais parecidas
    colors = {b'\0\0\0\0': 0}
    order = [b'\0\0\0\0']
    for _, cells in portraits:
        for row in cells:
            for c in row:
                if c[3] == 0:
                    continue
                if c not in colors:
                    colors[c] = -1
    allc = [c for c in colors if c != b'\0\0\0\0']
    if len(allc) > 255:
        pal, near = reduce_colors([cells for _, cells in portraits])
        order = [b'\0\0\0\0'] + pal

        def index_of(k, y, x, c):
            return 0 if c[3] == 0 else 1 + near(c)
    else:
        order += allc
        lut = {c: i for i, c in enumerate(order)}

        def index_of(k, y, x, c):
            return 0 if c[3] == 0 else lut[c]
    order += [b'\0\0\0\0'] * (256 - len(order))

    # textura nova: 512x512, retratos em 3 colunas x 3 linhas
    rows = [bytearray(512) for _ in range(512)]
    spots = {}
    for k, (nid, cells) in enumerate(portraits):
        x, y = CELL * (k % 3), CELL * (k // 3)
        spots[nid] = (x, y)
        for yy in range(CELL):
            for xx in range(CELL):
                rows[y + yy][x + xx] = index_of(k, yy, xx, cells[yy][xx])
    pixels = b''.join(bytes(rows[511 - y]) for y in range(512))  # de baixo para cima, como as outras

    d = bytearray(base)
    np_, words, nf, no, objs = names(d)
    if 'TEX_purecharsel11' in objs:
        sys.exit('Esse charsel1 já tem a textura 11.')
    T, C = sections(d, 0xCCCC0300), sections(d, 0xCCCC0400)
    tmpl_t = objs.index('TEX_purecharsel09')
    tp, tn = T[tmpl_t]
    tcid = struct.unpack_from('<I', d, tp + 12)[0]
    cp, cn = C[tcid]
    file_of = struct.unpack_from('<H', d, np_ + 16 + 32 * nf + 32 * tmpl_t + 30)[0]
    new_file, clt_id, tex_id = nf, no, no + 1
    # seção 0x0400 (paleta) e 0x0300 (textura) copiando o formato das da textura 09
    clut = bytearray(d[cp:cp + 8 + 4 * cn])
    struct.pack_into('<I', clut, 8, clt_id)
    struct.pack_into('<I', clut, 8 + 16, 256)
    for i, c in enumerate(order):
        clut[8 + 20 + 4 * i:8 + 24 + 4 * i] = c
    # a seção 0x0300 declara 200 bytes a mais que cabeçalho + pixels, e a seção seguinte começa logo
    # depois dos pixels (é assim no disco); a cópia segue o mesmo formato
    tex = bytearray(d[tp:tp + 8 + 28 + 512 * 512])
    struct.pack_into('<II', tex, 8, tex_id, clt_id)
    tex[8 + 28:8 + 28 + len(pixels)] = pixels
    # índice de nomes: um arquivo (a .bmp) e dois objetos
    fname = d[np_ + 16 + 32 * file_of:np_ + 16 + 32 * file_of + 32].split(b'\0')[0].replace(b'purecharsel09', b'purecharsel11')
    ins_file = fname.ljust(32, b'\0')
    ins_objs = b''.join(n.encode().ljust(30, b'\0') + struct.pack('<H', new_file) for n in ('CLT_purecharsel11', 'TEX_purecharsel11'))
    end = np_ + 8 + 4 * words
    files_end = np_ + 16 + 32 * nf
    d[end:end] = ins_objs
    d[files_end:files_end] = ins_file
    struct.pack_into('<III', d, np_ + 4, words + (32 + 64) // 4, nf + 1, no + 2)
    # as seções novas entram antes do fim do arquivo (a seção 0xCCCC0005 seguida de 0xCCCCFF01)
    tail = d.rfind(struct.pack('<I', 0xCCCC0005))
    if tail < 0 or struct.unpack_from('<I', d, tail + 12)[0] != 0xCCCCFF01:
        sys.exit('Não achei o fim do charsel1 (0xCCCC0005 + 0xCCCCFF01).')
    d[tail:tail] = bytes(clut) + bytes(tex)

    os.makedirs(A.saida, exist_ok=True)
    comp = zlib.compressobj(9, zlib.DEFLATED, 31)
    # gzip com o nome dentro, como os do disco (FNAME)
    hdr = b'\x1f\x8b\x08\x08' + b'\0\0\0\0' + b'\x00\x03' + b'charsel1.tmp\0'
    body = zlib.compress(bytes(d), 9)[2:-4]
    gz = hdr + body + struct.pack('<II', zlib.crc32(bytes(d)) & 0xFFFFFFFF, len(d) & 0xFFFFFFFF)
    open(os.path.join(A.saida, 'charsel1.ccs'), 'wb').write(gz)
    lines = ['# Retratos da tela de seleção (feito por kit-mods/selecao.py): tabela 0x5DBB20, 12 bytes por',
             '# personagem: textura (10 = TEX_purecharsel11, a nova do charsel1.ccs desta pasta), x, y, 168, 168.']
    for nid, (x, y) in sorted(spots.items()):
        a = TABLE + 12 * nid
        lines += [f'# personagem {nid}', f'0 {a:08x} 4 0000000a', f'0 {a + 4:08x} 4 {(y << 16) | x:08x}',
                  f'0 {a + 8:08x} 4 {(CELL << 16) | CELL:08x}']
    open(os.path.join(A.saida, 'selecao.patch'), 'w', newline='\r\n').write('\n'.join(lines) + '\n')
    print(f'charsel1.ccs: {len(base)} -> {len(d)} bytes, textura nova com {len(portraits)} retrato(s), '
          f'{len([c for c in order if c != order[0]])} cores; selecao.patch gravado')


if __name__ == '__main__':
    main()
