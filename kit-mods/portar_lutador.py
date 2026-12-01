#!/usr/bin/env python3
"""Converte a ficha de lutador de um personagem do Ultimate Ninja 3 (PAL) para o Ultimate Ninja 5 (PAL).

Lê os dois executáveis da SUA cópia dos jogos e gera um arquivo .lutador para a pasta
motor-un5\\mods\\ (fora do Git). Nenhum dado do jogo está neste script: só o formato.

Uso:
  python kit-mods/portar_lutador.py SLES_552.37 SLES_556.05 motor-un5/mods/kks.lutador
         [--id 8] [--modelo 70] [--carga 0x2000000] [--sem-escala]

O que a ficha tem (bloco de 0xE0 bytes, apontado pela tabela de lutadores):
  +00 número   +04 nome (Shift-JIS)   +08 arquivo de animações (2xxxbod1.ccs)
  +0C..+1C  cinco tabelas: nomes de modelo/textura/objetos, esferas de acerto, funções
  +28/+2C   lista de comandos (entradas do controle e o golpe que cada uma puxa)
  +38/+3C   golpes, itens de 0x4C bytes
  +44/+48   lista de animações (ponteiros para nomes ANM_...)
  +58..+DC  física: velocidades, pulo, distâncias

Diferenças entre os jogos, tratadas aqui:
  - comandos: UN3 = 7 nomes (idiomas) + cabeçalho de 1 palavra + 17 palavras (0x64 bytes);
              UN5 = 2 nomes + cabeçalho de 2 palavras + as mesmas 17 palavras (0x54 bytes).
  - o UN5 roda 1,2x mais rápido: velocidade de cada golpe (+04, ponto fixo 8.8) e parte da
    física foram multiplicadas por 1,2 no Kakashi; aplicamos o mesmo fator (--sem-escala desliga).
  - ponteiros: textos que o UN5 já tem apontam para os dele; os outros vão junto no arquivo;
    funções do personagem viram as do personagem modelo do UN5 na mesma posição.
  - com --codigo-portado (saída do portar_codigo.py), as funções do personagem viram as
    do código dele traduzido para o UN5, e esse código vai junto no mesmo arquivo
    (versão 2 do .lutador: o cabeçalho traz também a função que constrói o lutador).
"""
import argparse, json, os, struct, sys

TEXT = 0x100000
HDR = 0x180
UN3_FIGHTERS = 0x484730
UN4_FIGHTERS = 0x579530
UN5_FIGHTERS = 0x5AC8C0
BLOCK = 0xE0
CMD3, CMD5 = 0x64, 0x54
MOVE = 0x4C
SCALED = (0x60, 0x64, 0x68, 0x6C, 0x70, 0x74, 0x78, 0x7C, 0x9C, 0xA0, 0xA4, 0xA8, 0xAC, 0xB0)
FLAGS = {0x10: 0x8C, 0x11: 0x8D}  # cabeçalho dos comandos: bandeiras do UN3 -> UN5


def shift(v, steps):
    """steps: [(a partir de, quanto somar)], do maior para o menor."""
    for start, add in steps:
        if v >= start:
            return v + add
    return v


def convert_command_un4(d):
    """UN4 -> UN5: só os índices que o UN5 aumentou depois do UN4 (64 personagens comuns):
      palavra 7, byte 0:  a partir de 6 +2
      palavra 14, baixo:  6..0xA +1, 0xB..0x17 +5, a partir de 0x18 +6"""
    d = list(d)
    b0 = d[7] & 0xFF
    if b0 != 0xFF:
        d[7] = (d[7] & ~0xFF) | shift(b0, [(6, 2)])
    lo = d[14] & 0xFFFF
    if lo != 0xFFFF:
        d[14] = (d[14] & 0xFFFF0000) | shift(lo, [(0x18, 6), (0xB, 5), (6, 1)])
    return d


def convert_command(d):
    """Índices de tabelas gerais do motor que o UN5 aumentou. Regras tiradas comparando
    os 35 personagens que existem nos dois jogos (1.128 comandos, todos batem):
      palavra 7, byte 0:  6..0x13 +2, a partir de 0x14 +3   (tipo de reação ao golpe)
      palavra 13, alto:   a partir de 0x4B +1
      palavra 14, alto:   todos +1
      palavra 14, baixo:  6..0xA +1, 0xB..0x16 +5, a partir de 0x17 +6
    0xFF / 0xFFFF querem dizer "nenhum" e ficam como estão."""
    d = list(d)
    b0 = d[7] & 0xFF
    if b0 != 0xFF:
        d[7] = (d[7] & ~0xFF) | shift(b0, [(0x14, 3), (6, 2)])
    hi = d[13] >> 16
    if hi != 0xFFFF:
        d[13] = (shift(hi, [(0x4B, 1)]) << 16) | (d[13] & 0xFFFF)
    hi, lo = d[14] >> 16, d[14] & 0xFFFF
    if hi != 0xFFFF:
        hi += 1
    if lo != 0xFFFF:
        lo = shift(lo, [(0x17, 6), (0xB, 5), (6, 1)])
    d[14] = (hi << 16) | lo
    return d


class Elf:
    def __init__(self, path):
        self.d = open(path, 'rb').read()
        self.end = TEXT + len(self.d) - HDR

    def off(self, a):
        return a - TEXT + HDR

    def has(self, a):
        return TEXT <= a < self.end

    def u32(self, a):
        return struct.unpack_from('<I', self.d, self.off(a))[0]

    def raw(self, a, n):
        return self.d[self.off(a):self.off(a) + n]

    def cstr(self, a):
        o = self.off(a)
        return self.d[o:self.d.index(b'\0', o)]

    def find_str(self, s):
        """Endereço de um texto igual (com o zero final), ou None."""
        key = s + b'\0'
        o = self.d.find(key, HDR)
        while o >= 0:
            if o == HDR or self.d[o - 1] == 0:
                return o - HDR + TEXT
            o = self.d.find(key, o + 1)
        return None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('origem', help='executável do jogo de origem (UN3 SLES_552.37 ou UN4 SLES_554.81)')
    ap.add_argument('un5')
    ap.add_argument('saida')
    ap.add_argument('--jogo', choices=('un3', 'un4'), default='un3', help='de qual jogo vem a ficha')
    ap.add_argument('--id', type=lambda x: int(x, 0), default=8, help='número do personagem no jogo de origem')
    ap.add_argument('--novo-id', type=lambda x: int(x, 0), help='número dele no UN5 (padrão: o mesmo)')
    ap.add_argument('--codigo', nargs=2, metavar=('ANTIGO', 'NOVO'), help='troca o código nos nomes (ex.: nrw nr4)')
    ap.add_argument('--modelo', type=lambda x: int(x, 0), default=70, help='personagem do UN5 cujo código roda a ficha')
    ap.add_argument('--carga', type=lambda x: int(x, 0), default=0x2000000, help='endereço na memória extra do motor (0x2000000 em diante, fora dos 32 MB do jogo)')
    ap.add_argument('--sem-escala', action='store_true')
    ap.add_argument('--codigo-portado', metavar='PASTA', help='pasta gerada pelo portar_codigo.py (código traduzido do personagem)')
    a = ap.parse_args()

    un4 = a.jogo == 'un4'
    if un4:
        a.sem_escala = True  # o UN4 já tem as velocidades do UN5
    novo = a.id if a.novo_id is None else a.novo_id
    old_code, new_code = (a.codigo[0].encode(), a.codigo[1].encode()) if a.codigo else (b'', b'')
    if a.codigo and len(old_code) != len(new_code):
        sys.exit('O código novo precisa ter o mesmo tamanho do antigo.')
    rename = (lambda s: s.replace(old_code, new_code)) if a.codigo else (lambda s: s)
    u3, u5 = Elf(a.origem), Elf(a.un5)
    b3 = u3.u32((UN4_FIGHTERS if un4 else UN3_FIGHTERS) + 8 * a.id + 4)
    b5 = u5.u32(UN5_FIGHTERS + 8 * a.modelo + 4)
    if not (u3.has(b3) and u5.has(b5)) or u3.u32(b3) != a.id or u5.u32(b5) != a.modelo:
        sys.exit('Tabela de lutadores não confere: são mesmo os jogos PAL (UN3/UN4 e UN5)?')
    ported = None
    if a.codigo_portado:
        info = json.load(open(os.path.join(a.codigo_portado, 'portado.json')))
        ported = {'funcoes': info['funcoes'], 'pecas': [(int(x, 16), os.path.join(a.codigo_portado, f)) for x, f in info['pecas']],
                  'construtor': int(info['construtor'], 16), 'bloco_em': [int(x, 16) for x in info.get('bloco_em', [])]}
    f3 = lambda k: u3.u32(b3 + k)
    f5 = lambda k: u5.u32(b5 + k)

    tabs = [f3(k) for k in (0x0C, 0x10, 0x14, 0x18, 0x1C)]
    lo = min(tabs + [f3(0x3C), f3(0x48)])
    cmds = f3(0x2C)
    if not (lo < cmds and cmds + f3(0x28) * CMD3 <= b3):
        sys.exit('Layout da ficha diferente do esperado (comandos não ficam no fim).')
    # tudo de lo até os comandos é copiado como está (tabelas, lista de animações, golpes)
    region = bytearray(u3.raw(lo, cmds - lo))
    # nomes escritos dentro das tabelas +0C..+18 (modelo, texturas, objetos)
    if a.codigo:
        a0, a1 = f3(0x0C) - lo, f3(0x1C) - lo
        region[a0:a1] = region[a0:a1].replace(old_code, new_code)
    base = a.carga
    reloc = lambda p: p - lo + base

    pool = bytearray()
    pool_at = {}
    pool_fix = []  # (bytearray, offset no buffer, deslocamento no pool)
    stats = {'texto_un5': 0, 'texto_copiado': 0, 'funcao': 0, 'interno': 0}

    def text(buf, o, p3):
        s = rename(u3.cstr(p3))
        hit = u5.find_str(s) if s else None
        if hit:
            struct.pack_into('<I', buf, o, hit)
            stats['texto_un5'] += 1
            return
        if s not in pool_at:
            pool_at[s] = len(pool)
            pool.extend(s + b'\0')
            while len(pool) % 4:
                pool.append(0)
        pool_fix.append((buf, o, pool_at[s]))
        stats['texto_copiado'] += 1

    def word(buf, o):
        return struct.unpack_from('<I', buf, o)[0]

    # +18: a última palavra da tabela é uma função; +1C: lista de funções terminada em zero
    for k, nxt in ((0x18, 0x1C), (0x1C, None)):
        t, t5 = f3(k), f5(k)
        size = (f3(nxt) if nxt else min(x for x in (f3(0x48), f3(0x3C)) if x > t)) - t
        for j in range(0, size, 4):
            v = word(region, t - lo + j)
            if v and u3.has(v) and v < 0x400000:
                if ported and '%x' % v in ported['funcoes']:
                    struct.pack_into('<I', region, t - lo + j, int(ported['funcoes']['%x' % v], 16))
                    stats['funcao'] += 1
                    continue
                w5 = u5.u32(t5 + j)
                if not w5:
                    sys.exit(f'Função do UN3 em +{k:02X}+{j:X} sem par no modelo do UN5')
                struct.pack_into('<I', region, t - lo + j, w5)
                stats['funcao'] += 1

    # +48: lista de animações
    for i in range(f3(0x44)):
        o = f3(0x48) - lo + 4 * i
        text(region, o, word(region, o))

    # +3C: golpes (+28 e +40 são textos; +04 tem a velocidade em 8.8)
    for i in range(f3(0x38)):
        o = f3(0x3C) - lo + i * MOVE
        for k in (0x28, 0x40):
            p = word(region, o + k)
            if p:
                text(region, o + k, p)
        if not a.sem_escala:
            v = word(region, o + 4)
            hi = v >> 16
            if hi:
                struct.pack_into('<I', region, o + 4, (min(0xFFFF, int(hi * 1.2)) << 16) | (v & 0xFFFF))

    # comandos no formato do UN5
    count = f3(0x28)
    cmd = bytearray()
    for i in range(count):
        o = cmds + i * CMD3
        hdr = u3.u32(o + 0x1C)
        if hdr & 0xFFFF != a.id:
            sys.exit(f'Comando {i}: cabeçalho {hdr:08X} não é do personagem {a.id}')
        flags = hdr >> 16 if un4 else FLAGS.get(hdr >> 16, hdr >> 16)
        cmd += struct.pack('<IIII', u5.u32(f5(0x2C)), u5.u32(f5(0x2C) + 4),
                           ((0x8000 | novo) << 16) | i, (flags << 16) | novo)
        words = struct.unpack('<17I', u3.raw(o + 0x20, 17 * 4))
        cmd += struct.pack('<17I', *(convert_command_un4(words) if un4 else convert_command(words)))
    assert len(cmd) == count * CMD5

    # bloco
    blk = bytearray(u3.raw(b3, BLOCK))
    struct.pack_into('<I', blk, 0, novo)
    text(blk, 4, f3(4))
    text(blk, 8, f3(8))
    for k in (0x0C, 0x10, 0x14, 0x18, 0x1C, 0x3C, 0x48):
        struct.pack_into('<I', blk, k, reloc(f3(k)))
        stats['interno'] += 1
    if not a.sem_escala:
        for k in SCALED:
            struct.pack_into('<f', blk, k, struct.unpack_from('<f', blk, k)[0] * 1.2)

    # montagem: região, comandos, bloco, textos
    out = bytearray(region)
    while len(out) % 16:
        out.append(0)
    cmd_at = base + len(out)
    out += cmd
    while len(out) % 16:
        out.append(0)
    blk_at = base + len(out)
    struct.pack_into('<I', blk, 0x2C, cmd_at)
    out += blk
    pool_base = base + len(out)
    for buf, o, po in pool_fix:
        struct.pack_into('<I', buf, o, pool_base + po)
    # os buffers mudaram depois da cópia: monta de novo com os valores finais
    out = bytearray(region)
    while len(out) % 16:
        out.append(0)
    out += cmd
    while len(out) % 16:
        out.append(0)
    out += blk + pool
    builder = 0
    if ported:
        # código e dados traduzidos, cada um no endereço para o qual foi gerado
        for at, path in sorted(ported['pecas']):
            if at < base + len(out):
                sys.exit(f'O código portado (0x{at:X}) cai em cima da ficha (até 0x{base + len(out):X}).')
            out += bytes(at - base - len(out)) + open(path, 'rb').read()
        builder = ported['construtor']
        for at in ported['bloco_em']:  # o registro que o construtor lê aponta para a ficha
            struct.pack_into('<I', out, at - base, blk_at)
    if base + len(out) > 0x4000000:
        sys.exit('Não cabe no espaço livre (até 0x4000000, o fim da memória extra do motor).')

    head = (b'LUTA' + struct.pack('<IIIIII', 2, base, len(out), blk_at, novo, builder) if ported
            else b'LUTA' + struct.pack('<IIIII', 1, base, len(out), blk_at, novo))
    open(a.saida, 'wb').write(head + out)
    print(f'{a.saida}: {len(out)} bytes em 0x{base:X}, bloco 0x{blk_at:X}, comandos 0x{cmd_at:X} ({count})'
          + (f', código próprio (construtor 0x{builder:X})' if builder else ''))
    print(f'  golpes {f3(0x38)}, animações {f3(0x44)}, textos do UN5 {stats["texto_un5"]}, '
          f'textos copiados {stats["texto_copiado"]}, funções {stats["funcao"]}'
          + ('' if a.sem_escala else ', velocidades x1,2'))


if __name__ == '__main__':
    main()
