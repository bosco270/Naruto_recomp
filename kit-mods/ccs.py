#!/usr/bin/env python3
"""Lê arquivos CCS (CyberConnect2) extraídos por cvm.py e exporta as texturas em PNG.

Uso:
  python kit-mods/ccs.py secoes  kit-mods/extraido/3nrw3pct.ccs
  python kit-mods/ccs.py png     kit-mods/extraido/3nrw3pct.ccs kit-mods/extraido/png

Formato (o que já foi confirmado):
  cada seção = u32 tipo (0xCCCCxxxx) + u32 tamanho em palavras de 4 bytes + dados.
  0xCCCC0001 cabeçalho ("CCSF" + nome), 0xCCCC0002 índice de nomes,
  0xCCCC0400 paleta: id, ?, ?, ?, quantidade, cores RGBA (alfa do PS2: 0x80 = opaco),
  0xCCCC0300 textura: id, id da paleta, ?, [?, PSM, ?, ?], log2 largura, log2 altura, ?, ?, ?, pixels.
Só texturas de 4 e 8 bits com paleta, por enquanto.
"""
import os, struct, sys, zlib


def sections(data):
    p = 0
    while p + 8 <= len(data):
        kind, words = struct.unpack_from('<II', data, p)
        if words == 0 and (kind >> 16) != 0xCCCC:  # marcadores vazios entre seções
            p += 8
            continue
        if (kind >> 16) != 0xCCCC or p + 8 + words * 4 > len(data):
            break
        yield kind, p, data[p + 8:p + 8 + words * 4]
        p += 8 + words * 4


def unswizzle_clut(colors):
    """Paletas de 256 cores do PS2 (CSM1) trocam os blocos 8-15 e 16-23 de cada 32.
    Não usado: nos CCS do UN5 a paleta já vem linear."""
    if len(colors) != 256:
        return colors
    out = list(colors)
    for base in range(0, 256, 32):
        out[base + 8:base + 16], out[base + 16:base + 24] = colors[base + 16:base + 24], colors[base + 8:base + 16]
    return out


def png(path, width, height, rgba):
    def chunk(tag, body):
        return struct.pack('>I', len(body)) + tag + body + struct.pack('>I', zlib.crc32(tag + body) & 0xFFFFFFFF)
    raw = b''.join(b'\0' + rgba[y * width * 4:(y + 1) * width * 4] for y in range(height))
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0))
                + chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))


def textures(data):
    cluts, out = {}, []
    secs = list(sections(data))
    for kind, _, body in secs:
        if kind == 0xCCCC0400 and len(body) >= 20:
            cid = struct.unpack_from('<I', body, 0)[0]
            count = struct.unpack_from('<I', body, 16)[0]
            cols = [body[20 + i * 4:24 + i * 4] for i in range(min(count, (len(body) - 20) // 4))]
            cols = [bytes((c[0], c[1], c[2], min(255, c[3] * 2))) for c in cols]
            cluts[cid] = cols  # o CCS já guarda a paleta em ordem linear (testado em 12 retratos)
    for kind, off, body in secs:
        if kind != 0xCCCC0300 or len(body) < 28:
            continue
        tid, cid = struct.unpack_from('<II', body, 0)
        psm = body[13]
        w, h = 1 << body[16], 1 << body[17]
        pix = body[28:]
        pal = cluts.get(cid)
        if pal is None or psm not in (0x13, 0x14):
            out.append((tid, w, h, psm, None))
            continue
        if psm == 0x13:
            idx = pix[:w * h]
        else:
            idx = bytes(v for b in pix[:w * h // 2] for v in (b & 15, b >> 4))
        black = b'\0\0\0\0'
        out.append((tid, w, h, psm, b''.join(pal[i] if i < len(pal) else black for i in idx)))
    return out


def main():
    if len(sys.argv) < 3 or sys.argv[1] not in ('secoes', 'png'):
        sys.exit(__doc__)
    data = open(sys.argv[2], 'rb').read()
    if sys.argv[1] == 'secoes':
        for kind, off, body in sections(data):
            print(f'{off:#08x} {kind:#010x} {len(body):>8} bytes')
        return
    dest = sys.argv[3] if len(sys.argv) > 3 else '.'
    os.makedirs(dest, exist_ok=True)
    stem = os.path.splitext(os.path.basename(sys.argv[2]))[0]
    for tid, w, h, psm, rgba in textures(data):
        if rgba is None:
            print(f'{stem}: textura {tid} {w}x{h} PSM {psm:#x} ainda não suportada')
            continue
        name = os.path.join(dest, f'{stem}_{tid}.png')
        png(name, w, h, rgba)
        print(name)


if __name__ == '__main__':
    main()
