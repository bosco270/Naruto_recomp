#!/usr/bin/env python3
"""Porta um personagem de uma custom (mod) feita sobre o Ultimate Ninja 5 PAL para o nosso UN5.

Lê a ISO da SUA cópia da custom e o executável do SEU UN5 PAL. Nada do jogo está neste script:
o que sai (o .lutador, o código e os arquivos do personagem) fica em pastas fora do Git.

Uso:
  python kit-mods/portar_custom.py dump_iso_custom/CUSTOM.iso motor-un5/dados-locais/SLES_556.05 PASTA
         --id 121 --novo-id 88 --nome IRK [--codigo-nome irk] [--carga 0x2020000] [--codigo 0x2028000]
         [--janela motor-un5/mods/codigo-portado]

Por que é mais simples que o UN3/UN4: a custom é o próprio UN5 PAL com arquivos a mais. O motor,
a ficha (bloco 0xE0, comandos 0x54, golpes 0x4C) e as funções do jogo são os mesmos, então nada é
traduzido: só muda de lugar.
  - personagens novos da custom ficam em módulos extras carregados na memória do jogo
    (PRG/MOD.BIN e o fim de PRG/TEXT*.BIN), em endereços que no nosso jogo são do heap;
  - a ficha (tabelas, comandos, golpes, animações, o registro que o construtor lê, a tabela
    virtual) vai inteira para a memória extra do motor (--carga), com os ponteiros refeitos;
  - o código próprio (construtor e funções do personagem, e as funções dos módulos extras que
    ele chama) vai para --codigo, com chamadas, saltos e endereços (lui + ori/addiu/lw/sw)
    refeitos, e vira uma janela de código para o tradutor (<END>_<NOME>.bin e .txt);
  - cada função do jogo que ele chama e cada texto do executável para o qual a ficha aponta é
    conferido com o SEU UN5: se a custom mudou alguma coisa ali, o relatório avisa.

Gera em PASTA: <nome>.lutador (versão 2), <END>_<NOME>.bin/.txt (ou na --janela), os arquivos
do personagem tirados do DATA.CVM (1/2/3<código>...ccs), o banco de som dele tirado do
SNDDATA.BIN (<código>.som, vai para motor-un5/mods) e relatorio.log.
"""
import argparse, collections, os, re, struct, sys, zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cvm import iso_files, SECTOR  # noqa: E402

TEXT, HDR = 0x100000, 0x180
ELF_END = 0x617A80          # fim do código e dos dados do executável (PAL)
EXTRA = (0x928900, 0xA28900)  # memória que a custom tirou do heap para os módulos dela
BLOCK = 0xE0


def u32(b, o):
    return struct.unpack_from('<I', b, o)[0]


def sx16(v):
    return v - 0x10000 if v & 0x8000 else v


class Mem:
    """Memória da custom: executável + módulos (o último que cobre um endereço vale)."""

    def __init__(self):
        self.segs = []  # (início, bytes, nome)

    def add(self, base, data, name):
        self.segs.append((base, data, name))

    def seg(self, a):
        for base, data, name in reversed(self.segs):
            if base <= a < base + len(data):
                return base, data, name
        return None

    def has(self, a):
        return self.seg(a) is not None

    def where(self, a):
        s = self.seg(a)
        return s[2] if s else None

    def w(self, a):
        base, data, _ = self.seg(a)
        return u32(data, a - base)

    def raw(self, a, n):
        base, data, _ = self.seg(a)
        return data[a - base:a - base + n]

    def cstr(self, a, limit=256):
        base, data, _ = self.seg(a)
        o = a - base
        e = data.find(b'\0', o, o + limit)
        return data[o:e] if e >= 0 else None


def is_extra(a):
    return EXTRA[0] <= a < EXTRA[1]


# ---------------------------------------------------------------- código

def fields(w):
    return w >> 26, (w >> 21) & 31, (w >> 16) & 31, w & 0xFFFF


def branch_target(a, w):
    """Destino de um desvio relativo (beq/bne/blez/bgtz/regimm e as versões 'likely'), ou None."""
    op, rs, rt, imm = fields(w)
    if op in (4, 5, 6, 7, 0x14, 0x15, 0x16, 0x17) or (op == 1 and rt in (0, 1, 2, 3, 0x10, 0x11, 0x12, 0x13)):
        return a + 4 + 4 * sx16(imm)
    if op == 0x11 and rs == 8:  # bc1f/bc1t
        return a + 4 + 4 * sx16(imm)
    return None


def function_extent(mem, start):
    """Instruções de uma função (seguindo os desvios até jr ra), chamadas e saltos para fora."""
    seen, walked, calls, tails = set(), set(), set(), set()
    todo = [start]
    while todo:
        a = todo.pop()
        while a not in walked:
            if not mem.has(a):
                sys.exit(f'Função 0x{start:X}: o código sai da memória conhecida em 0x{a:X}')
            walked.add(a)
            seen.add(a)
            w = mem.w(a)
            op = w >> 26
            if op == 3:  # jal
                calls.add((a & 0xF0000000) | ((w & 0x3FFFFFF) << 2))
                a += 4
                continue
            if op == 2:  # j
                t = (a & 0xF0000000) | ((w & 0x3FFFFFF) << 2)
                seen.add(a + 4)
                if 0 <= t - start < 0x2000 and mem.where(t) == mem.where(start):
                    todo.append(t)  # salto dentro da própria função
                else:
                    tails.add(t)  # salto para outra função (chamada de cauda)
                break
            if op == 0 and (w & 0x3F) == 8:  # jr
                seen.add(a + 4)
                break
            t = branch_target(a, w)
            if t is not None:
                todo.append(t)
                if op == 4 and fields(w)[1] == 0 and fields(w)[2] == 0:  # b (beq zero,zero)
                    seen.add(a + 4)
                    break
            a += 4
    return seen, calls, tails


def lui_pairs(mem, ins):
    """(endereço do lui, [(endereço do uso, tipo)], valor) para cada lui seguido de usos do mesmo
    registrador dentro da função (ori/addiu rt,rt / lw,sw,... off(rt)), até ele ser reescrito."""
    out = []
    addrs = sorted(ins)
    idx = {a: i for i, a in enumerate(addrs)}
    for a in addrs:
        w = mem.w(a)
        op, rs, rt, imm = fields(w)
        if op != 0x0F or rt == 0:
            continue
        uses = []
        hi = imm << 16
        i = idx[a] + 1
        while i < len(addrs) and addrs[i] - a <= 4 * 24:
            b = addrs[i]
            w2 = mem.w(b)
            op2, rs2, rt2, imm2 = fields(w2)
            if op2 in (0x09, 0x0D) and rs2 == rt:   # addiu/ori rX, rt, lo
                uses.append((b, 'ori' if op2 == 0x0D else 'addiu', hi | imm2 if op2 == 0x0D else (hi + sx16(imm2)) & 0xFFFFFFFF))
                if rt2 == rt:
                    break
            elif op2 in (0x20, 0x21, 0x23, 0x24, 0x25, 0x27, 0x28, 0x29, 0x2B, 0x31, 0x37, 0x39, 0x3F, 0x1E, 0x1F) and rs2 == rt:
                uses.append((b, 'mem', (hi + sx16(imm2)) & 0xFFFFFFFF))
                if op2 in (0x20, 0x21, 0x23, 0x24, 0x25, 0x27, 0x37) and rt2 == rt:
                    break  # load que reescreve o próprio registrador
            else:
                # outra instrução que escreve no registrador encerra
                dst = None
                if op2 == 0:
                    dst = (w2 >> 11) & 31
                elif op2 in (0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x18, 0x19, 0x20, 0x21, 0x23, 0x24, 0x25, 0x27, 0x37):
                    dst = rt2
                if dst == rt:
                    break
            i += 1
        out.append((a, uses, hi))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('iso', help='ISO da custom')
    ap.add_argument('un5', help='executável do UN5 PAL (SLES_556.05)')
    ap.add_argument('saida')
    ap.add_argument('--id', type=lambda x: int(x, 0), required=True, help='número do personagem na custom')
    ap.add_argument('--novo-id', type=lambda x: int(x, 0), required=True, help='número dele no nosso UN5')
    ap.add_argument('--nome', required=True, help='nome curto da janela de código (ex.: IRK)')
    ap.add_argument('--codigo-nome', help='código de 3 letras dos arquivos (padrão: o do arquivo de animações)')
    ap.add_argument('--carga', type=lambda x: int(x, 0), default=0x2020000)
    ap.add_argument('--codigo', type=lambda x: int(x, 0), default=0x2028000,
                    help='onde fica o código próprio; 0 = logo depois da ficha (arredondado a 0x1000)')
    ap.add_argument('--janela', help='pasta para <END>_<NOME>.bin/.txt (motor-un5/mods/codigo-portado)')
    ap.add_argument('--sem-arquivos', action='store_true', help='não extrai os .ccs do DATA.CVM')
    ap.add_argument('--sem-som', action='store_true', help='não extrai o banco de som do SNDDATA.BIN')
    ap.add_argument('--som-tabela', type=lambda x: int(x, 0),
                    help='onde fica a entrada de som (12 bytes) do personagem na custom; sem isto: a tabela do '
                         'executável (0x4156B0) até o 95 e a tabela estendida 0x950AA0 (a partir do 94) depois')
    ap.add_argument('--modelo', type=lambda x: int(x, 0), default=70,
                    help='personagem do UN5 em que a ficha da custom foi feita (70 = Kakashi Shippuden)')
    ap.add_argument('--animacoes-do-modelo', action='store_true',
                    help='as animações do corpo (0..0x45) que a ficha da custom deixou vazias ou trocadas por outras '
                         '(carregar chakra nxs0/sxn0, hxn0/1/4...) voltam a ser as do modelo, com o código do '
                         'personagem, quando o arquivo 2<código>bod1 tem a animação')
    ap.add_argument('--arremesso-do-modelo', action='store_true',
                    help='os quadros do arremesso de item (bloco +0x8C e +0x90; o lutador guarda em +0x114/+0x118) '
                         'ficam os do modelo (Kakashi: 6 e 10; a custom deu 8 e 12 ao Iruka)')
    ap.add_argument('--chakra-do-modelo', action='store_true',
                    help='quando a custom tirou o triângulo + bolinha e o carregar chakra (comando 0 com entrada 0, '
                         'comando 1 trocado): usa os comandos 0 e 1, os golpes 0, 1, 4 e 5 e as animações 0x46..0x49 '
                         '(chb00, chb02, cha00, do arquivo cha0 do 1o jutsu) do modelo')
    ap.add_argument('--listar', action='store_true', help='só lista os personagens que a custom tem (número e código)')
    ap.add_argument('--analisar', action='store_true',
                    help='só analisa (sem gravar arquivos do personagem) e no fim escreve uma linha JSON: com os números')
    A = ap.parse_args()
    if A.analisar:
        A.sem_arquivos = A.sem_som = True
        A.codigo = 0
    os.makedirs(A.saida, exist_ok=True)
    log = []

    def note(s):
        log.append(s)
        print(s)

    # ---- ISO: executável, módulos e DATA.CVM
    with open(A.iso, 'rb') as f:
        files = iso_files(f)

        def read(path):
            lba, size = files[path]
            f.seek(lba * SECTOR)
            return f.read(size)
        cnf = read('/SYSTEM.CNF').decode('latin1')
        boot = re.search(r'cdrom0:\\([^;]+)', cnf).group(1).upper()
        elf = read('/' + boot)
        mods = {p: read(p) for p in files if p.startswith('/PRG/') and p.endswith('.BIN')}
        cvm_at = files.get('/DATA/DATA.CVM')
        snd_at = files.get('/DATA/SNDDATA.BIN')
    pal = open(A.un5, 'rb').read()

    def char_member(want):
        # um arquivo do DATA.CVM da custom pelo nome de dentro do gzip (descompactado)
        if not cvm_at:
            return None
        with open(A.iso, 'rb') as f:
            f.seek(cvm_at[0] * SECTOR)
            data = f.read(cvm_at[1])
        key = b'\0' + want.encode() + b'\0'
        pos = data.find(want.encode() + b'\0')
        while pos >= 0:
            st = data.rfind(b'\x1f\x8b\x08', max(0, pos - 64), pos)
            if st >= 0:
                try:
                    return zlib.decompressobj(31).decompress(data[st:st + (8 << 20)])
                except zlib.error:
                    pass
            pos = data.find(want.encode() + b'\0', pos + 1)
        return None
    mem = Mem()
    mem.add(TEXT, elf[HDR:], 'ELF')
    loaded = {}
    for p, b in sorted(mods.items()):
        if b[:4] != b'MWo3':
            continue
        base = u32(b, 8)
        if p.endswith(('/ADV.BIN', '/ETC.BIN')):
            continue  # Master Mode e menus: na batalha o lugar deles é do BTL.BIN
        loaded[p] = base
    for p in sorted(loaded, key=lambda p: loaded[p]):
        mem.add(loaded[p], mods[p], p.split('/')[-1])
    note(f'Custom: {boot}, módulos ' + ', '.join(f'{p.split("/")[-1]} em 0x{a:X}' for p, a in sorted(loaded.items(), key=lambda x: x[1])))

    def pal_raw(a, n):
        o = a - TEXT + HDR
        return pal[o:o + n]

    if A.listar:
        # todos os pares (construtor, bloco) cujo bloco cita um arquivo de animações ...bod1.ccs
        vistos = set()
        for base, data, name in mem.segs:
            if not is_extra(base):
                continue
            for o in range(0, len(data) - 8, 4):
                b, k = u32(data, o), u32(data, o + 4)
                if not (is_extra(k) and mem.has(k) and is_extra(b) and mem.has(b) and (mem.w(b) >> 16) == 0x27BD):
                    continue
                n8 = mem.cstr(mem.w(k + 8)) if mem.has(mem.w(k + 8)) else None
                cid = mem.w(k)
                if n8 and n8.endswith(b'bod1.ccs') and cid < 1000 and cid not in vistos:
                    vistos.add(cid)
                    print(f'PERSONAGEM {cid} {n8.decode()[1:4]}')
        return

    # ---- ficha: o par (construtor, bloco) do personagem nos módulos da custom
    builder = block = None
    for base, data, name in mem.segs:
        if not is_extra(base):
            continue
        for o in range(0, len(data) - 8, 4):
            b, k = u32(data, o), u32(data, o + 4)
            if is_extra(k) and mem.has(k) and mem.w(k) == A.id and is_extra(b) and mem.has(b) and (mem.w(b) >> 16) == 0x27BD:
                name8 = mem.cstr(mem.w(k + 8)) if mem.has(mem.w(k + 8)) else None
                if name8 and name8.endswith(b'bod1.ccs'):
                    builder, block = b, k
                    break
        if block:
            break
    if not block:
        sys.exit(f'Não achei o personagem {A.id} nos módulos da custom.')
    anim = mem.cstr(mem.w(block + 8)).decode()
    code3 = A.codigo_nome or anim[1:4]
    note(f'Personagem {A.id}: bloco 0x{block:X}, construtor 0x{builder:X}, animações "{anim}" (código {code3})')

    # +0x08 (nome do arquivo de animações) fica de fora: na custom esses nomes de quase todos ficam
    # juntos num lugar só, longe do resto; ele vai junto como texto de fora da ficha
    ptrs = [mem.w(block + k) for k in (0x0C, 0x10, 0x14, 0x18, 0x1C, 0x2C, 0x3C, 0x48, 0x54)]
    lo = min(p for p in ptrs if is_extra(p))
    hi = builder if lo < builder <= lo + 0x20000 else block + BLOCK
    if not (lo <= block and block + BLOCK <= hi):
        sys.exit('A ficha não fica antes do construtor como esperado.')
    note(f'Ficha: 0x{lo:X}..0x{hi:X} ({hi - lo} bytes): {mem.w(block + 0x28)} comandos, '
         f'{mem.w(block + 0x38)} golpes, {mem.w(block + 0x44)} animações')

    # ---- código próprio: construtor, funções da ficha e tudo o que elas chamam nos módulos
    roots = {builder}
    for a in range(lo, hi, 4):
        v = mem.w(a)
        if is_extra(v) and not (lo <= v < hi) and mem.has(v) and (mem.w(v) >> 16) == 0x27BD:
            roots.add(v)
        elif is_extra(v) and lo <= v < hi:
            pass
    funcs = {}
    game_calls = collections.Counter()
    todo = sorted(roots)
    while todo:
        f0 = todo.pop()
        if f0 in funcs:
            continue
        ins, calls, tails = function_extent(mem, f0)
        funcs[f0] = ins
        for t in calls | tails:
            if is_extra(t):
                if t in tails and t not in roots:
                    pass
                todo.append(t)
            else:
                game_calls[t] += 1
    # saltos (j) para dentro de outra função ficam como estão se caem numa função copiada
    note(f'Código: {len(funcs)} funções, {sum(len(s) for s in funcs.values())} instruções')
    for f0 in sorted(funcs):
        note(f'  0x{f0:X} ({mem.where(f0)}): {len(funcs[f0])} instruções')

    # conferir as funções do jogo chamadas
    bad = 0
    for t, n in sorted(game_calls.items()):
        same = elf[t - TEXT + HDR:t - TEXT + HDR + 0x100] == pal_raw(t, 0x100) if t < ELF_END else None
        if t >= ELF_END:
            src = mem.where(t)
            note(f'  AVISO: chamada para 0x{t:X} ({src}), fora do executável: conferir à mão')
            bad += 1
        elif not same:
            note(f'  AVISO: a função 0x{t:X} é diferente na custom (chamada {n}x)')
            bad += 1
    note(f'Funções do jogo chamadas: {len(game_calls)}, ' + ('todas iguais às do UN5 PAL' if not bad else f'{bad} para conferir'))

    # ---- layout novo
    new_of = {}  # endereço antigo -> novo (só pontos de entrada e a ficha inteira)
    delta = A.carga - lo
    extra_data = {}  # dados dos módulos usados pelo código, fora da ficha: antigo -> bytes

    # dados de fora da ficha que o código usa (lui + ...): copiados para depois da ficha
    pairs_by_func = {f0: lui_pairs(mem, ins) for f0, ins in funcs.items()}
    for f0, pairs in pairs_by_func.items():
        for a, uses, hiv in pairs:
            for b, kind, v in uses:
                if is_extra(v) and not (lo <= v < hi) and v not in funcs and v not in extra_data:
                    s = mem.cstr(v, 128)
                    if s is not None and len(s) >= 3 and all(32 <= c < 127 for c in s):
                        extra_data[v] = s + b'\0'
                    else:
                        extra_data[v] = mem.raw(v, 0x40)
                        note(f'  AVISO: dado 0x{v:X} (usado em 0x{b:X}) copiado com 64 bytes: conferir o tamanho')
    v8 = mem.w(block + 8)
    if not (lo <= v8 < hi):
        extra_data[v8] = mem.cstr(v8) + b'\0'
    out = bytearray(mem.raw(lo, hi - lo))
    while len(out) % 16:
        out.append(0)
    for v in sorted(extra_data):
        new_of[v] = A.carga + len(out)
        out += extra_data[v]
        while len(out) % 16:
            out.append(0)
    if A.codigo == 0:
        # sobra 0x1000 para os textos que as opções acrescentam no fim da ficha
        A.codigo = (A.carga + len(out) + 0x1000 + 0xFFF) & ~0xFFF
        note(f'Código próprio em 0x{A.codigo:X} (logo depois da ficha)')
    if A.carga + len(out) > A.codigo:
        sys.exit(f'A ficha (até 0x{A.carga + len(out):X}) passa do lugar do código (0x{A.codigo:X}).')
    # funções: uma depois da outra, na ordem dos endereços antigos
    code = bytearray()
    starts = {}
    for f0 in sorted(funcs):
        ins = funcs[f0]
        a0, a1 = min(ins), max(ins) + 4
        if a0 != f0:
            # desvio para trás do início: copia desde o primeiro
            pass
        starts[f0] = (A.codigo + len(code), a0, a1)
        code += mem.raw(a0, a1 - a0)
        while len(code) % 16:
            code.append(0)

    def map_addr(v):
        """Endereço antigo -> novo, ou None se não é de nada que mudou de lugar."""
        if lo <= v < hi:
            return v + delta
        if v in new_of:
            return new_of[v]
        for f0, (n0, a0, a1) in starts.items():
            if a0 <= v < a1:
                return n0 + (v - a0)
        return None

    # ---- dados de fora da ficha que o código usa: os ponteiros de dentro deles também mudam de lugar
    # (no Tobi o registro logo depois da ficha começa com o endereço do bloco dele; copiado sem
    # corrigir, o jogo procurava a ficha num lugar vazio e a luta não começava)
    for v, data in extra_data.items():
        if data.endswith(b'\0') and len(data) < 0x40 and b'\0' not in data[:-1]:
            continue  # texto
        base_n = new_of[v] - A.carga
        for k in range(0, len(data) - 3, 4):
            x = u32(data, k)
            if x and x != v + k:
                n = map_addr(x)
                if n is not None:
                    struct.pack_into('<I', out, base_n + k, n)
                    note(f'  dado 0x{v:X} +0x{k:X}: ponteiro 0x{x:X} -> 0x{n:X}')

    # ---- ficha: ponteiros
    fixed = collections.Counter()
    for o in range(0, hi - lo, 4):
        v = u32(out, o)
        if is_extra(v):
            n = map_addr(v)
            if n is None:
                note(f'  AVISO: a ficha aponta para 0x{v:X} ({mem.where(v)}) em +0x{o:X}, que não veio junto')
                continue
            struct.pack_into('<I', out, o, n)
            fixed['ponteiro da ficha'] += 1
        elif TEXT <= v < ELF_END and v % 4 == 0 and mem.has(v):
            # texto ou dado do executável: precisa ser igual no nosso UN5
            s = mem.cstr(v, 64)
            ref = elf[v - TEXT + HDR:v - TEXT + HDR + 32] == pal_raw(v, 32)
            if s and len(s) >= 3 and all(32 <= c < 127 for c in s):
                if pal_raw(v, len(s) + 1) != s + b'\0':
                    note(f'  AVISO: texto "{s.decode()}" (0x{v:X}) diferente no UN5 PAL')
                fixed['texto do executável'] += 1
            elif not ref and v >= 0x400000:
                fixed['dado do executável diferente'] += 1
    # o número do personagem
    struct.pack_into('<I', out, block - lo, A.novo_id)
    # o triângulo + bolinha (comando 0, golpes 0 e 1, animações chb00/chb02) e o carregar chakra
    # (comando 1, entrada 0x40000 = segurar para baixo, golpes 4 e 5, animação cha00): as animações
    # vêm do arquivo cha0 do 1o jutsu. Na custom eles podem vir tirados (comando 0 com entrada 0, o 1
    # trocado por uma cópia do 3, as animações 0x46..0x49 vazias), quando os dois jutsus dela são
    # arquivos cha1. Com --chakra-do-modelo eles viram os do modelo; o 1o jutsu precisa ser um cha0
    # (jutsus.txt / janela de habilidades).
    if A.chakra_do_modelo:
        tblk = u32(pal, 0x5AC8C0 + 8 * A.modelo + 4 - TEXT + HDR)
        tw = lambda a: u32(pal, a - TEXT + HDR)
        tcmd, tmv, tn, tan = tw(tblk + 0x2C), tw(tblk + 0x3C), tw(tblk + 0x38), tw(tblk + 0x48)
        ccmd, cmv, cn, can = mem.w(block + 0x2C), mem.w(block + 0x3C), mem.w(block + 0x38), mem.w(block + 0x48)
        tcmds = [[tw(tcmd + 0x54 * i + 4 * j) for j in range(21)] for i in range(tw(tblk + 0x28))]
        ccmds = [[mem.w(ccmd + 0x54 * i + 4 * j) for j in range(21)] for i in range(mem.w(block + 0x28))]
        # golpes citados no fim dos comandos (pares de 16 bits em +0x40..+0x48): o número de um golpe
        # do modelo no personagem sai dos comandos que os dois têm iguais (mesma entrada e começo)
        votes = collections.defaultdict(collections.Counter)
        for i in range(3, min(len(tcmds), len(ccmds), 20)):
            t, c = tcmds[i], ccmds[i]
            if t[4] != c[4] or t[20] != c[20]:
                continue
            for j in range(16, 19):
                for sh in (0, 16):
                    h, g = (t[j] >> sh) & 0xFFFF, (c[j] >> sh) & 0xFFFF
                    if h < 0xFFF0 and g < 0xFFF0:
                        votes[h][g] += 1

        cache = {}

        def map_move(h):
            """Golpe do modelo -> golpe do personagem: o que os comandos em comum indicam; sem
            comando em comum, o de conteúdo mais parecido (mesma animação, mais campos iguais;
            no empate, o mesmo número). No Tobi o pulo do Kakashi (0x29) é o 0x28 dele."""
            if h >= 0xFFF0:
                return h
            if h in cache:
                return cache[h]
            if votes[h]:
                best = votes[h].most_common(1)[0][0]
            else:
                t = [tw(tmv + 0x4C * h + 4 * j) for j in range(19)]
                best, bs = h, -1
                for g in range(cn):
                    c = [mem.w(cmv + 0x4C * g + 4 * j) for j in range(19)]
                    if (c[0] & 0xFFFF) != (t[0] & 0xFFFF):
                        continue
                    sc = sum(x == y for x, y in zip(t, c)) * 2 + (g == h)
                    if sc > bs:
                        best, bs = g, sc
                if bs < 0:
                    note(f'  AVISO: golpe {h:#x} do modelo sem par no personagem: ficou {h:#x}')
                elif best != h:
                    note(f'  golpe {h:#x} do modelo -> {best:#x} do personagem (o mais parecido)')
            cache[h] = best
            return best
        hdr = ccmds[2][2] & 0xFFFF0000  # cabeçalho como o dos outros comandos dela
        # o cima + bolinha só quando a custom tirou quando o comando 1 dela não tem a entrada do modelo (no Iruka era cópia do 3)
        cmds, moves, anims = [], [], []
        # o Y + bolinha é genérico: sempre o do modelo (o próprio da custom não roda no nosso jogo;
        # no Tobi ficava sem fazer nada)
        cmds.append(0); moves += [0, 1]; anims += [0x46, 0x47, 0x48]
        if len(ccmds) > 1 and ccmds[1][4] != tcmds[1][4]:
            cmds.append(1); moves += [4, 5]; anims.append(0x49)
        for i in cmds:
            cmd = list(tcmds[i])
            for j in range(16, 19):
                cmd[j] = (map_move(cmd[j] >> 16) << 16) | map_move(cmd[j] & 0xFFFF)
            cmd[2] = hdr | (cmd[2] & 0xFFFF)
            for j, v in enumerate(cmd):
                struct.pack_into('<I', out, ccmd + 0x54 * i - lo + 4 * j, v)
        for i in moves:
            m = pal[tmv + 0x4C * i - TEXT + HDR:tmv + 0x4C * i + 0x4C - TEXT + HDR]
            out[cmv - lo + 0x4C * i:cmv - lo + 0x4C * i + 0x4C] = m
        names = []
        for k in anims:
            v = tw(tan + 4 * k)  # textos do executável: valem igual no nosso jogo
            struct.pack_into('<I', out, can - lo + 4 * k, v)
            e = pal.index(b'\0', v - TEXT + HDR)
            names.append(pal[v - TEXT + HDR:e].decode() or '-')
        if cmds:
            note(f'Chakra: comando(s) {cmds}, golpes {moves} e animações {[hex(k) for k in anims]} ({", ".join(names)}) '
                 f'do {A.modelo}; golpes citados: ' + ', '.join(f'{h:#x}->{v:#x}' for h, v in sorted(cache.items())))
        else:
            note('Chakra: o personagem já tem o Y + bolinha e o cima + bolinha dele (nada trocado)')
    # o registro que o construtor passa para 0x218820 (copiado para o lutador): os campos +14..+1B
    # dizem as casas de jutsu próprias. Na custom são as do número novo dela (2*id, 2*id+1, numa
    # tabela de jutsus aumentada que o nosso jogo não tem): ficam como no registro do modelo.
    RECORDS = {70: 0x5326A0, 57: 0x4E9410}
    rec = None
    for f0 in funcs:
        for a in sorted(funcs[f0]):
            if mem.w(a) == (0x0C000000 | (0x218820 >> 2)):
                for pa, uses, hiv in pairs_by_func[f0]:
                    for b, kind, v in uses:
                        if (lo <= v < hi or v in new_of) and 0 < a - b <= 16 and ((mem.w(b) >> 16) & 31) == 4:
                            rec = v
    if rec is not None and A.modelo in RECORDS:
        # o registro pode estar dentro da ficha ou entre os dados copiados para depois dela (no Tobi,
        # que ficava pedindo os jutsus 216/217 e o triângulo + bolinha não puxava ultimate nenhum)
        o = rec - lo if lo <= rec < hi else new_of[rec] - A.carga
        old = out[o + 0x14:o + 0x1C]
        out[o + 0x14:o + 0x1C] = pal_raw(RECORDS[A.modelo] + 0x14, 8)
        note(f'Registro do construtor 0x{rec:X}: +14..+1B {old.hex()} -> {bytes(out[o + 0x14:o + 0x1C]).hex()} (como o do {A.modelo})')

    # ---- código: chamadas, saltos e endereços
    for f0, (n0, a0, a1) in starts.items():
        ins = funcs[f0]
        for a in sorted(ins):
            if not (a0 <= a < a1):
                continue
            w = mem.w(a)
            o = n0 - A.codigo + (a - a0)
            op = w >> 26
            if op in (2, 3):
                t = (a & 0xF0000000) | ((w & 0x3FFFFFF) << 2)
                if is_extra(t):
                    n = map_addr(t)
                    if n is None:
                        sys.exit(f'0x{a:X}: {"jal" if op == 3 else "j"} 0x{t:X} para código que não veio junto')
                    struct.pack_into('<I', code, o, (op << 26) | ((n >> 2) & 0x3FFFFFF))
                    fixed['chamada própria' if op == 3 else 'salto próprio'] += 1
                continue
            t = branch_target(a, w)
            if t is not None and not (a0 <= t < a1):
                sys.exit(f'0x{a:X}: desvio para 0x{t:X}, fora da função copiada (0x{a0:X}..0x{a1:X})')
        for a, uses, hiv in pairs_by_func[f0]:
            hits = [(b, kind, v, map_addr(v)) for b, kind, v in uses if is_extra(v)]
            if not hits:
                continue
            if any(n is None for _, _, _, n in hits):
                for b, kind, v, n in hits:
                    if n is None:
                        note(f'  AVISO: 0x{b:X} usa 0x{v:X} ({mem.where(v)}), que não veio junto')
                continue
            if len(uses) != len(hits):
                note(f'  AVISO: o lui em 0x{a:X} serve a endereços de fora e de dentro: conferir')
            # um lui só para todos os usos: a parte alta tem de servir a todos
            new_hi = None
            for b, kind, v, n in hits:
                h = (n >> 16) if kind == 'ori' else ((n + 0x8000) >> 16)
                if new_hi is None:
                    new_hi = h
                elif new_hi != h:
                    sys.exit(f'0x{a:X}: o lui serve a endereços que ficaram com partes altas diferentes')
            oa = starts[f0][0] - A.codigo + (a - a0)
            struct.pack_into('<I', code, oa, (mem.w(a) & 0xFFFF0000) | new_hi)
            for b, kind, v, n in hits:
                ob = starts[f0][0] - A.codigo + (b - a0)
                low = (n & 0xFFFF) if kind == 'ori' else ((n - (new_hi << 16)) & 0xFFFF)
                struct.pack_into('<I', code, ob, (mem.w(b) & 0xFFFF0000) | low)
                fixed['endereço (lui)'] += 1

    # ---- arremesso de item (L2): o bloco tem a quantidade (+0x80, 3 para quase todos) e dois quadros
    # (+0x8C, +0x90) que o lutador copia para +0x10C/+0x114/+0x118. A custom deu 8 e 12 ao Iruka
    # (nenhum personagem do UN5 PAL passa de 10 no segundo); com --arremesso-do-modelo ficam os do modelo.
    if A.arremesso_do_modelo:
        tblk = u32(pal, 0x5AC8C0 + 8 * A.modelo + 4 - TEXT + HDR)
        olds = []
        for k in (0x80, 0x8C, 0x90):
            v = u32(pal, tblk + k - TEXT + HDR)
            olds.append(f'+{k:#x} {u32(out, block - lo + k)}->{v}')
            struct.pack_into('<I', out, block - lo + k, v)
        note('Arremesso de item do modelo: ' + ', '.join(olds))

    # ---- animações do corpo: a ficha cita cada animação pelo nome (ANM_p<código><nome>, procurada nos
    # arquivos do personagem). A custom pode deixar casas vazias ou com outra animação no lugar (no
    # Iruka: o carregar chakra, golpes 0x1A..0x27 = nxs0, sig0, sxn0, ficou sem a 1a e a última).
    # Com --animacoes-do-modelo, cada casa até 0x45 em que o modelo tem um nome e o arquivo de corpo
    # do personagem tem a mesma animação recebe esse nome; a provocação (prv) fica a da custom.
    if A.animacoes_do_modelo:
        bod = char_member(f'2{code3}bod1.tmp')
        if bod is None:
            note('  AVISO: 2' + code3 + 'bod1 não achado no DATA.CVM: --animacoes-do-modelo ignorado')
        else:
            tblk = u32(pal, 0x5AC8C0 + 8 * A.modelo + 4 - TEXT + HDR)
            tw = lambda a: u32(pal, a - TEXT + HDR)
            tan, can = tw(tblk + 0x48), mem.w(block + 0x48)

            def pal_str(v):
                o = v - TEXT + HDR
                return pal[o:pal.index(b'\0', o)]

            def my_str(v):
                return mem.cstr(v) if mem.has(v) else b''
            changed = []
            for k in range(min(0x46, tw(tblk + 0x44), mem.w(block + 0x44))):
                tn, cn = pal_str(tw(tan + 4 * k)), my_str(mem.w(can + 4 * k))
                if len(tn) < 9 or not tn.startswith(b'ANM_p'):
                    continue
                want = b'ANM_p' + code3.encode() + tn[8:]
                if want == cn or b'prv' in cn[8:] or want + b'\0' not in bod:
                    continue
                # o texto vai no fim da ficha (antes do código)
                while len(out) % 4:
                    out.append(0)
                at = A.carga + len(out)
                out.extend(want + b'\0')
                struct.pack_into('<I', out, can - lo + 4 * k, at)
                changed.append(f'{k:#x} {cn[8:].decode() or "-"}->{tn[8:].decode()}')
            while len(out) % 16:
                out.append(0)
            note('Animações do modelo: ' + (', '.join(changed) or 'nenhuma mudou'))

    # ---- montagem
    if A.codigo < A.carga + len(out):
        sys.exit('Sobreposição entre ficha e código.')
    total = bytearray(out) + bytes(A.codigo - A.carga - len(out)) + code
    blk_new = block + delta
    bld_new = map_addr(builder)
    head = b'LUTA' + struct.pack('<IIIIII', 2, A.carga, len(total), blk_new, A.novo_id, bld_new)
    lut = os.path.join(A.saida, f'{code3}.lutador')
    open(lut, 'wb').write(head + total)
    win = A.janela or A.saida
    os.makedirs(win, exist_ok=True)
    stem = f'{A.codigo:08X}_{A.nome.upper()}'
    open(os.path.join(win, stem + '.bin'), 'wb').write(code)
    with open(os.path.join(win, stem + '.txt'), 'w', newline='\n') as t:
        for f0 in sorted(starts):
            t.write(f'{stem}:{starts[f0][0] - A.codigo:x}\n')
    note(f'{lut}: {len(total)} bytes em 0x{A.carga:X}, bloco 0x{blk_new:X}, construtor 0x{bld_new:X}')
    note(f'janela de código: {stem}.bin ({len(code)} bytes) em {win}')
    for k, v in sorted(fixed.items()):
        note(f'  {k:<28} {v}')

    # ---- arquivos do personagem no DATA.CVM
    if not A.sem_arquivos and cvm_at:
        with open(A.iso, 'rb') as f:
            f.seek(cvm_at[0] * SECTOR)
            data = f.read(cvm_at[1])
        pat = re.compile(rb'^[123]' + re.escape(code3.encode()) + rb'[a-z0-9_]*\.tmp$')
        pos = data.find(b'\x1f\x8b\x08')
        got = 0
        while pos >= 0:
            flg = data[pos + 3]
            if flg & 8:
                p = pos + 10 + ((2 + (u32(data, pos + 10) & 0xFFFF)) if flg & 4 else 0)
                e = data.find(b'\0', p, p + 64)
                name = data[p:e] if e > 0 else b''
                if pat.match(name):
                    d = zlib.decompressobj(31)
                    chunk = data[pos:pos + (8 << 20)]
                    body = d.decompress(chunk)
                    packed = chunk[:len(chunk) - len(d.unused_data)]
                    dest = os.path.join(A.saida, name.decode().replace('.tmp', '.ccs'))
                    # a camada de mods quer o arquivo como está no disco (gzip com o nome dentro)
                    open(dest, 'wb').write(packed)
                    note(f'arquivo {os.path.basename(dest)}: {len(body)} bytes ({len(packed)} compactado)')
                    got += 1
            pos = data.find(b'\x1f\x8b\x08', pos + 1)
        note(f'{got} arquivo(s) do personagem')

    # ---- som: o banco IECS do personagem no SNDDATA.BIN. A tabela de som guarda, por personagem,
    # (posição no SNDDATA.BIN, tamanho do cabeçalho, tamanho dos dados); o banco começa com
    # "IECSsreV" e repete os dois tamanhos em +0x1C/+0x20. Os dados começam no setor depois do
    # cabeçalho, então o banco inteiro é cabeçalho arredondado + dados, arredondado.
    if not A.sem_som and snd_at:
        cands = [A.som_tabela] if A.som_tabela else (
            [0x4156B0 + 12 * A.id] if A.id < 96 else []) + ([0x950AA0 + 12 * (A.id - 94)] if A.id >= 94 else [])
        bank = None
        with open(A.iso, 'rb') as f:
            for e in cands:
                if not (mem.has(e) and mem.has(e + 8)):
                    continue
                off, hs, ds = mem.w(e), mem.w(e + 4), mem.w(e + 8)
                if off == 0xFFFFFFFF or not hs or off + hs + ds > snd_at[1]:
                    continue
                total = ((hs + 0x7FF) & ~0x7FF) + ds
                total = (total + 0x7FF) & ~0x7FF
                f.seek(snd_at[0] * SECTOR + off)
                b = f.read(min(total, snd_at[1] - off))
                if b[:8] != b'IECSsreV' or u32(b, 0x1C) != hs or u32(b, 0x20) != ds:
                    note(f'  AVISO: a entrada de som em 0x{e:X} não aponta para um banco IECS ({off:#x})')
                    continue
                bank = (e, off, hs, ds, b)
                break
        if bank:
            e, off, hs, ds, b = bank
            dest = os.path.join(A.saida, code3 + '.som')
            open(dest, 'wb').write(b)
            note(f'som: entrada 0x{e:X} -> banco em 0x{off:X} do SNDDATA.BIN (cabeçalho 0x{hs:X}, dados 0x{ds:X}): '
                 f'{os.path.basename(dest)}, {len(b)} bytes')
        else:
            note('  AVISO: banco de som não encontrado (use --som-tabela); o personagem fica com o som do modelo')

    open(os.path.join(A.saida, 'relatorio.log'), 'w', encoding='utf-8', newline='\r\n').write('\n'.join(log) + '\n')
    if A.analisar:
        import json
        fl = lambda a: struct.unpack('<f', struct.pack('<I', mem.w(a)))[0]
        an = mem.w(block + 0x48)
        sufixos = []
        for k in range(mem.w(block + 0x44)):
            v = mem.w(an + 4 * k)
            nm = mem.cstr(v) if mem.has(v) else None
            sufixos.append(nm.decode('latin1')[8:] if nm and nm.startswith(b'ANM_p') else '')
        texto = '\n'.join(log)
        info = {
            'id': A.id, 'codigo': code3, 'ficha': hi - lo, 'comandos': mem.w(block + 0x28),
            'golpes': mem.w(block + 0x38), 'animacoes': mem.w(block + 0x44),
            'funcoes': len(funcs), 'instrucoes': sum(len(v) for v in funcs.values()),
            'fora': texto.count('que não veio junto'), 'jogo_diferente': texto.count('é diferente na custom'),
            'btl': texto.count('(BTL.BIN), fora do executável'),
            'corpo': [round(fl(block + 0x58), 1), round(fl(block + 0x5C), 1), round(fl(block + 0x60), 1)],
            'sufixos': sufixos,
        }
        print('JSON:' + json.dumps(info, ensure_ascii=False))


if __name__ == '__main__':
    main()
