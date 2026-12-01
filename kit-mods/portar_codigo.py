#!/usr/bin/env python3
"""Traduz o código de um personagem do Ultimate Ninja 4 (PAL) para rodar no Ultimate Ninja 5 (PAL).

Lê os dois executáveis da SUA cópia dos jogos. Nada do jogo está neste script.

Uso:
  python kit-mods/portar_codigo.py SLES_554.81 SLES_556.05 PASTA [--id 57] [--novo-id 74]
         [--codigo 0x938000] [--dados 0x936000] [--nome NR4]

Gera em PASTA:
  codigo.bin        o código do personagem, religado ao UN5, para o endereço --codigo
  dados.bin         tabelas virtuais e dados próprios dele, para o endereço --dados
  <END>_<NOME>.bin  cópia do código para o tradutor, e <END>_<NOME>.txt com onde cada função
                    começa; com --janela motor-un5\\mods\\codigo-portado o construir.bat os
                    acha sozinho (os dois vão para lá, o resto fica em PASTA)
  portado.json      para o portar_lutador.py --codigo-portado
  relatorio.log     o que foi traduzido e o que ficou para conferir

Como funciona: o código do personagem é copiado inteiro (os desvios continuam valendo) e
cada instrução que aponta para fora dele é refeita para o UN5:
  - chamadas: para a função correspondente do UN5 (religar.py);
  - endereços de dados: para o dado correspondente, ou para uma cópia nos dados dele;
  - variáveis do gp: para a correspondente; constantes do gp: para uma igual no UN5;
  - campos: o deslocamento de cada campo pelo mapa de campos (o lutador do UN5 tem os
    mesmos campos, alguns em outro lugar);
  - números que o UN5 mudou (tamanho do lutador, estados da tabela comum), quando a mesma
    instrução existe na versão do UN5 do personagem;
  - o número do personagem nas conferências de tipo (lw x,0x68(...) / li y,ID).
"""
import argparse, bisect, collections, hashlib, json, os, pickle, struct, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from religar import (Religador, MEMOPS, LOADST, UN4_FIGHTERS, sx, access_key, reach, block_code, refs_of)

ALU_IMM = {0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x18, 0x19}


def changed_number(old, new):
    """Números que o UN5 mudou de um jeito conhecido: o tamanho de estruturas (o lutador
    perdeu 0x300 bytes) e os estados da tabela comum (do 6 em diante, +2). Índices das
    tabelas do próprio personagem ficam como no UN4: a ficha portada é a do UN4."""
    if old >= 0x1000 and new >= 0x1000 and abs(new - old) <= 0x400:
        return True
    return 6 <= old < 0x200 and new == old + 2


def helper_type(w_old, w_new):
    """Tipo do objeto auxiliar (o clone do Naruto) passado em a2 para a funcao que o cria
    (0x74CA10, pelas funcoes do personagem): o UN5 tirou 3 da faixa 0x50..0x5F (UN4 0x5A e 0x59,
    UN5 0x57 e 0x56). Sem isso o jogo cria outro tipo de objeto, menor, e o +0x2D0 gravado logo
    depois estoura a memoria (o pra cima + bolinha travava o jogo, 28/11)."""
    old, new = w_old & 0xFFFF, w_new & 0xFFFF
    return (w_old >> 26) == 9 and ((w_old >> 16) & 31) == 6 and 0x50 <= old < 0x60 and new == old - 3


# Estados (buffs) do proprio Naruto que mudaram de numero: o "modo raposa" com pouca vida era o 0x43
# no UN4 e e o 0x39 no UN5 (passado em a1 para 0x310580 aplicar e 0x310D80 conferir). Com o numero do
# UN4 o jogo aplicava outro buff (28/11).
ESTADOS_UN4_UN5 = {0x43: 0x39}


def state_number(w_old, w_new):
    old, new = w_old & 0xFFFF, w_new & 0xFFFF
    return (w_old >> 26) == 9 and ((w_old >> 16) & 31) == 5 and ESTADOS_UN4_UN5.get(old) == new


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('un4')
    ap.add_argument('un5')
    ap.add_argument('saida')
    ap.add_argument('--id', type=int, default=57, help='número do personagem no UN4')
    ap.add_argument('--novo-id', type=int, default=74, help='número dele no UN5')
    ap.add_argument('--codigo', type=lambda x: int(x, 0), default=0x938000)
    ap.add_argument('--dados', type=lambda x: int(x, 0), default=0x936000)
    ap.add_argument('--nome', default='NR4')
    ap.add_argument('--janela', metavar='PASTA', help='onde pôr <END>_<NOME>.bin e .txt para o tradutor '
                    '(motor-un5\\mods\\codigo-portado); padrão: a própria PASTA de saída')
    A = ap.parse_args()
    t0 = time.time()
    rep = collections.Counter()
    notes = []
    log = lambda *x: print(*x, flush=True)

    log('Comparando os executáveis...')
    R = Religador(A.un4, A.un5, log)
    os.makedirs(A.saida, exist_ok=True)
    cache = os.path.join(A.saida, 'mapa.cache')
    key = hashlib.md5(R.E4.D + R.E5.D).hexdigest()
    try:
        with open(cache, 'rb') as f:
            k, R.pairs, R.DMAP, R.GMAP = pickle.load(f)
        if k != key:
            raise ValueError
        log('  (mapa guardado de uma rodada anterior)')
    except Exception:
        R.match()
        with open(cache, 'wb') as f:
            pickle.dump((key, R.pairs, R.DMAP, R.GMAP), f)
    E4, E5, L4, L5, pairs, DMAP, GMAP = R.E4, R.E5, R.L4, R.L5, R.pairs, R.DMAP, R.GMAP
    log(f'  ({time.time() - t0:.0f} s)')

    # ---------------------------------------------------------- o código do personagem
    reached = {}
    for i in range(100):
        b, blk = E4.w(UN4_FIGHTERS + 8 * i), E4.w(UN4_FIGHTERS + 8 * i + 4)
        if b in L4:
            reached[i] = reach(E4, L4, [b] + sorted(block_code(E4, L4, blk)))
    if A.id not in reached:
        sys.exit(f'Personagem {A.id} não está na tabela do UN4.')
    count = collections.Counter(f for s in reached.values() for f in s)
    mine = sorted(f for f in reached[A.id] if count[f] == 1)
    builder = E4.w(UN4_FIGHTERS + 8 * A.id)
    # o trecho contínuo em volta do construtor
    k = mine.index(builder)
    lo_i = hi_i = k
    while lo_i > 0 and mine[lo_i] - (mine[lo_i - 1] + 4 * L4[mine[lo_i - 1]]) < 0x400:
        lo_i -= 1
    while hi_i + 1 < len(mine) and mine[hi_i + 1] - (mine[hi_i] + 4 * L4[mine[hi_i]]) < 0x400:
        hi_i += 1
    REG_LO, REG_HI = mine[lo_i], mine[hi_i] + 4 * L4[mine[hi_i]]
    starts = set(a for a in L4 if REG_LO <= a < REG_HI)
    for i, w in enumerate(E4.W):  # funções só apontadas por tabelas
        if (REG_LO <= w < REG_HI and w % 4 == 0 and E4.base + 4 * i >= E4.te
                and (E4.w(w - 8) == 0x03E00008 or (E4.w(w - 8) == 0 and E4.w(w - 4) == 0) or E4.w(w) >> 16 == 0x27BD)):
            starts.add(w)
    PORT = sorted(starts)
    LP = {a: ((PORT[i + 1] if i + 1 < len(PORT) else REG_HI) - a) // 4 for i, a in enumerate(PORT)}
    NEW = {a: A.codigo + (a - REG_LO) for a in PORT}
    log(f'Código do personagem {A.id}: 0x{REG_LO:X}..0x{REG_HI:X} ({len(PORT)} funções, {REG_HI - REG_LO} bytes) '
        f'-> 0x{A.codigo:X}')

    def reloc_code(t):
        return A.codigo + (t - REG_LO) if REG_LO <= t < REG_HI else None

    flows = {a: R.flow_of(E4, a, LP[a]) for a in PORT}

    # ---------------------------------------------------------- mapa de campos
    log('Mapa de campos...')
    def new_sv():
        return collections.defaultdict(lambda: collections.defaultdict(collections.Counter))
    SVn, SVg = new_sv(), new_sv()
    CP = {}
    for a in PORT:
        b = pairs.get(a)
        if b in L5:
            CP[a] = b
            R.struct_votes(a, LP[a], b, SVn)
    for a in R.fighter_methods():
        b = pairs.get(a)
        if a in L4 and b in L5:
            R.struct_votes(a, L4[a], b, SVg)

    def best(c):
        (k5, n) = c.most_common(1)[0]
        return k5 if n / sum(c.values()) >= 0.7 else None

    def lookup(tag, off):
        for src, name in ((SVn, 'proprio'), (SVg, 'lutadores')):
            d = src.get(tag)
            if d and off in d:
                k5 = best(d[off])
                if k5:
                    return k5[1], name
        for src, name in ((SVn, 'proprio~'), (SVg, 'lutadores~')):
            d = src.get(tag)
            if not d:
                continue
            ks = sorted(d)
            i = bisect.bisect_left(ks, off)
            if 0 < i < len(ks):
                a5, b5 = best(d[ks[i - 1]]), best(d[ks[i]])
                if a5 and b5 and a5[1] - ks[i - 1] == b5[1] - ks[i]:
                    return off + a5[1] - ks[i - 1], name
        return None, None

    def map_struct(tag, off):
        n, how = lookup(tag, off)
        if n is None and off >= 0x180 and tag != 'THIS':
            n, how = lookup('THIS', off)
            how = how and 'como-lutador'
        return n, how

    # deslocamentos de qualquer base, pelas instruções alinhadas do próprio personagem
    OV = collections.defaultdict(collections.Counter)
    for a, b in CP.items():
        wa, wb = E4.words(a, LP[a]), E5.words(b, L5[b])
        for i, j in R.align(a, b, LP[a]):
            x, y = wa[i], wb[j]
            if x >> 26 == y >> 26 and x >> 26 in LOADST and ((x >> 21) & 31) not in (28, 29) and ((y >> 21) & 31) not in (28, 29):
                OV[sx(x)][sx(y)] += 1

    def ov_map(x):
        c = OV.get(x)
        if c:
            y, n = c.most_common(1)[0]
            if n == sum(c.values()) and (n >= 2 or x >= 0x100):
                return y
        return None

    # funções que procuram um personagem pelo número (comparam a1 com +0x68 de alguém)
    def takes_id(f):
        if f not in L4:
            return False
        ws = E4.words(f, L4[f])
        for i, w in enumerate(ws):
            if (w >> 26) in (4, 5) and 5 in ((w >> 21) & 31, (w >> 16) & 31):
                r = ((w >> 21) & 31) ^ ((w >> 16) & 31) ^ 5
                if any((ws[k] >> 26) == 0x23 and (ws[k] & 0xFFFF) == 0x68 and ((ws[k] >> 16) & 31) == r for k in range(max(0, i - 3), i)):
                    return True
        return False
    id_funcs = {}

    # ---------------------------------------------------------- dados
    GP4, GP5 = E4.gp, E5.gp
    G5VAL = {}
    for o in range(-0x8000, 0x8000, 4):
        if E5.has(GP5 + o):
            G5VAL.setdefault(E5.w(GP5 + o), []).append(o)

    def hi_uses(a):
        ws, I = E4.words(a, LP[a]), flows[a]
        uses = collections.defaultdict(list)
        for j, w in enumerate(ws):
            if I[j] is not None and (w >> 26) in MEMOPS:
                v = I[j].get((w >> 21) & 31)
                if isinstance(v, tuple) and v[0] == 'HI':
                    uses[v[2]].append((j, (v[1] + sx(w)) & 0xFFFFFFFF))
        return uses
    REFS = collections.defaultdict(set)
    for a in PORT:
        for us in hi_uses(a).values():
            for j, V in us:
                REFS[V].add(a)
    is_data = lambda V: E4.te <= V < 0x700000
    data = bytearray()
    DNEW = {}
    GRPS = []
    record_words = []

    # tabelas virtuais com funções do personagem: refeitas com as funções traduzidas
    for V in sorted(REFS):
        if not is_data(V):
            continue
        ents = []
        for k in range(64):
            w = E4.w(V + 4 * k)
            if k >= 2 and 0x400000 <= w < 0x700000 and E4.w(V + 4 * k + 4) == 0:
                break
            if not (w == 0 or E4.code(w) or 0x400000 <= w < 0x700000):
                break
            ents.append(w)
        if not any(reloc_code(w) for w in ents if E4.code(w)):
            continue
        y = DMAP.get(V)
        if not y:
            sys.exit(f'Tabela virtual 0x{V:X} sem correspondente no UN5.')
        out = bytearray()
        for k, w in enumerate(ents):
            if E4.code(w):
                n = reloc_code(w) or pairs.get(w)
                if n is None:
                    sys.exit(f'Tabela virtual 0x{V:X}: função 0x{w:X} sem par no UN5.')
            else:
                n = 0 if w == 0 else E5.w(y + 4 * k)  # tipo da classe: o do UN5
            out += struct.pack('<I', n)
        while len(data) % 16:
            data.append(0)
        DNEW[V] = A.dados + len(data)
        data += out
        notes.append(f'tabela virtual 0x{V:X}: {len(ents)} palavras em 0x{DNEW[V]:X}')
    # dados só dele e sem par no UN5: copiados (em grupos de endereços vizinhos)
    rec = E4.w(UN4_FIGHTERS + 8 * A.id + 4)
    cand = sorted(V for V in REFS if is_data(V) and V not in DNEW and (V not in DMAP or E4.w(V) == rec))
    groups = []
    for V in cand:
        if groups and V - groups[-1][-1] <= 0x60:
            groups[-1].append(V)
        else:
            groups.append([V])
    for g in groups:
        lo, last = g[0], g[-1]
        s = E4.cstr(last)
        size = (len(s) + 4) & ~3 if s and len(s) >= 3 and all(32 <= c < 127 for c in s) else 16
        blob = bytearray(E4.raw(lo, last + size - lo))
        while len(data) % 16:
            data.append(0)
        base = A.dados + len(data)
        data += blob
        GRPS.append((lo, last + size, base))
        for o in range(0, len(blob) - 3, 4):  # registro que aponta para a ficha
            if struct.unpack_from('<I', blob, o)[0] == rec:
                record_words.append(base + o)
        notes.append(f'dados 0x{lo:X}..0x{last + size:X} copiados para 0x{base:X}')
    DK = sorted(DMAP)

    def map_value(V):
        if E4.code(V):
            n = reloc_code(V)
            if n:
                return n, 'codigo-proprio'
            return (pairs[V], 'codigo') if V in pairs else (None, 'codigo-sem-par')
        if not is_data(V):
            return V, 'constante'
        for lo, hi, nb in GRPS:
            if lo <= V < hi:
                return nb + V - lo, 'copiado'
        if V in DNEW:
            return DNEW[V], 'tabela-virtual'
        if V in DMAP:
            return DMAP[V], 'par'
        k = bisect.bisect_right(DK, V) - 1
        if 0 <= k < len(DK) - 1 and V - DK[k] < 0x40 and DMAP[DK[k + 1]] - DK[k + 1] == DMAP[DK[k]] - DK[k]:
            return V + DMAP[DK[k]] - DK[k], 'par~'
        return None, 'dado-sem-par'

    GK = sorted(GMAP)

    def map_gp(o, wide):
        if o in GMAP:
            return GMAP[o], 'gp'
        k = bisect.bisect_right(GK, o) - 1
        if 0 <= k < len(GK) - 1 and GMAP[GK[k]] - GK[k] == GMAP[GK[k + 1]] - GK[k + 1] and GK[k + 1] - GK[k] <= 0x40:
            return o + GMAP[GK[k]] - GK[k], 'gp~'
        if o < -0x7000:  # constantes do compilador: procura o mesmo valor no UN5
            v = E4.w(GP4 + o)
            c = [x for x in G5VAL.get(v, []) if x < -0x7000] or G5VAL.get(v, [])
            if wide:
                v2 = E4.w(GP4 + o + 4)
                c = [x for x in c if x % 8 == o % 8 and E5.has(GP5 + x + 4) and E5.w(GP5 + x + 4) == v2]
            if c:
                return c[0], 'gp-constante'
        return None, None

    # ---------------------------------------------------------- tradução
    log('Traduzindo...')
    code = bytearray(REG_HI - REG_LO)
    cross = collections.Counter()
    for k in range(0, REG_HI - REG_LO, 4):
        struct.pack_into('<I', code, k, E4.w(REG_LO + k))
    for a in PORT:
        ws = E4.words(a, LP[a])
        I = flows[a]
        nw = list(ws)
        b = CP.get(a)
        m, wb, I5 = {}, None, None
        if b:
            wb = E5.words(b, L5[b])
            m = dict(R.align(a, b, LP[a]))
            I5 = R.flow_of(E5, b, L5[b])
        # endereços montados com lui + parte baixa
        for li, us in hi_uses(a).items():
            vals = []
            for j, V in us:
                n, how = map_value(V)
                rep['endereço: ' + how] += 1
                if n is None:
                    notes.append(f'0x{a + 4 * j:X}: endereço 0x{V:X} sem correspondente (mantido)')
                    n = V
                vals.append((j, V, n))
            if all(V == n for _, V, n in vals):
                continue
            hi = ((vals[0][2] + 0x8000) >> 16) & 0xFFFF
            nw[li] = (ws[li] & 0xFFFF0000) | hi
            for j, V, n in vals:
                lo = n - (hi << 16)
                if not -0x8000 <= lo < 0x8000:
                    sys.exit(f'0x{a + 4 * j:X}: 0x{V:X} -> 0x{n:X} não cabe com o mesmo lui')
                nw[j] = (ws[j] & 0xFFFF0000) | (lo & 0xFFFF)
        for i, w in enumerate(ws):
            op = w >> 26
            if op in (2, 3):
                t = ((w & 0x3FFFFFF) << 2) | (a & 0xF0000000)
                n = reloc_code(t)
                rep['chamada: ' + ('própria' if n else 'par')] += 1
                if n is None:
                    n = pairs.get(t)
                if n is None:
                    sys.exit(f'0x{a + 4 * i:X}: chamada 0x{t:X} sem par no UN5')
                nw[i] = (op << 26) | ((n >> 2) & 0x3FFFFFF)
                continue
            if I[i] is None:
                continue
            rs = (w >> 21) & 31
            # número do personagem: conferência de tipo e funções que procuram pelo número
            if op == 9 and rs == 0 and (w & 0xFFFF) == A.id:
                cast = any((ws[k] >> 26) == 0x23 and (ws[k] & 0xFFFF) == 0x68 for k in range(max(0, i - 2), i))
                call = next(((ws[k] & 0x3FFFFFF) << 2 for k in range(i + 1, min(len(ws), i + 3)) if ws[k] >> 26 == 3), None)
                if call is not None and call not in id_funcs:
                    id_funcs[call] = takes_id(call)
                if cast or (call is not None and id_funcs[call]):
                    nw[i] = (w & 0xFFFF0000) | A.novo_id
                    rep['número do personagem'] += 1
                    continue
            # estado da tabela comum (+0x188 no UN4): comparado com um número, que andou 2
            if op in (9, 0x0A, 0x0B, 0x0E) and 6 <= (w & 0xFFFF) < 0x200:
                st_reg = next(((ws[k] >> 16) & 31 for k in range(max(0, i - 2), i)
                               if (ws[k] >> 26) in (0x21, 0x25) and (ws[k] & 0xFFFF) == 0x188), None)
                rt = (w >> 16) & 31
                hit = False
                if st_reg is not None and op != 9 and rs == st_reg:
                    hit = True
                elif st_reg is not None and op == 9 and rs == 0:
                    hit = any((ws[k] >> 26) in (4, 5) and {(ws[k] >> 21) & 31, (ws[k] >> 16) & 31} == {rt, st_reg}
                              for k in range(i + 1, min(len(ws), i + 3)))
                if hit:
                    nw[i] = (w & 0xFFFF0000) | ((w & 0xFFFF) + 2)
                    rep['estado comum +2'] += 1
                    notes.append(f'0x{a + 4 * i:X}: estado 0x{w & 0xFFFF:X} -> 0x{(w & 0xFFFF) + 2:X}')
                    continue
            # números que o UN5 mudou, quando a mesma instrução existe na versão do UN5
            if (op in ALU_IMM and (rs == 0 or op not in MEMOPS) and i in m and wb[m[i]] >> 26 == op
                    and (wb[m[i]] & 0xFFFF) != (w & 0xFFFF) and ((wb[m[i]] >> 21) & 31) == rs and (wb[m[i]] & 0xFFFF) != A.id
                    and (changed_number(w & 0xFFFF, wb[m[i]] & 0xFFFF) or helper_type(w, wb[m[i]]) or state_number(w, wb[m[i]]))):
                nw[i] = (w & 0xFFFF0000) | (wb[m[i]] & 0xFFFF)
                rep['número como no UN5'] += 1
                notes.append(f'0x{a + 4 * i:X}: número 0x{w & 0xFFFF:X} -> 0x{wb[m[i]] & 0xFFFF:X} (como no UN5)')
                continue
            if op not in MEMOPS or rs == 0:
                continue
            v = I[i].get(rs)
            if isinstance(v, tuple) and v[0] == 'HI':
                continue
            if rs == 28:
                wide = op in (0x37, 0x3F, 0x1E, 0x1F)
                n, how = map_gp(sx(w), wide)
                if n is None and op == 0x37 and 0 < i and i + 2 < len(ws):
                    # constante de 8 bytes que o UN5 não tem: vai para os dados dele
                    p, q, r2 = ws[i - 1], ws[i + 1], ws[i + 2]
                    rA, rB = (p >> 16) & 31, (w >> 16) & 31
                    if ((p >> 26) == 9 and ((p >> 21) & 31) == 29 and (q >> 26) == 0x3F and ((q >> 21) & 31) == rA
                            and ((q >> 16) & 31) == rB and (q & 0xFFFF) == 0 and ((r2 >> 16) & 31) == rA
                            and (r2 >> 26) in (9, 0x0F, 0x23, 0x37) and ((r2 >> 21) & 31) != rA):
                        while len(data) % 8:
                            data.append(0)
                        la = A.dados + len(data)
                        data += E4.raw(GP4 + sx(w), 8)
                        hi = ((la + 0x8000) >> 16) & 0xFFFF
                        nw[i - 1] = (0x0F << 26) | (rB << 16) | hi
                        nw[i] = (0x37 << 26) | (rB << 21) | (rB << 16) | ((la - (hi << 16)) & 0xFFFF)
                        nw[i + 1] = (0x3F << 26) | (29 << 21) | (rB << 16) | (p & 0xFFFF)
                        rep['gp: constante copiada'] += 1
                        continue
                if n is None:
                    sys.exit(f'0x{a + 4 * i:X}: variável do gp {sx(w)} sem par no UN5')
                rep[how] += 1
                nw[i] = (w & 0xFFFF0000) | (n & 0xFFFF)
                continue
            if rs == 29 or v == 'SP' or (isinstance(v, tuple) and v[0] == 'A' and v[1] == 'SP'):
                continue
            k = access_key(I[i], w)
            if k is None or k[0] == 'ABS' or (isinstance(k[0], tuple) and k[0][0] == 'K'):
                if op in (9, 0x19):
                    # endereço de um campo a partir de um ponteiro sem etiqueta (outro lutador)
                    if sx(w) >= 0x400:
                        y, _ = map_struct('THIS', sx(w))
                        if y is not None and y != sx(w):
                            nw[i] = (w & 0xFFFF0000) | (y & 0xFFFF)
                            rep['campo: endereço pelo mapa do lutador'] += 1
                    continue
                if i in m and wb[m[i]] >> 26 == op:
                    if (wb[m[i]] & 0xFFFF) != (w & 0xFFFF):
                        nw[i] = (w & 0xFFFF0000) | (wb[m[i]] & 0xFFFF)
                        rep['campo: como no UN5'] += 1
                    continue
                y = ov_map(sx(w))
                if y is None and sx(w) >= 0x400:
                    y, _ = map_struct('THIS', sx(w))
                if y is not None and y != sx(w):
                    nw[i] = (w & 0xFFFF0000) | (y & 0xFFFF)
                    rep['campo: pelo deslocamento'] += 1
                elif y is None:
                    rep['campo: mantido (base desconhecida)'] += 1
                continue
            base_off = k[1] - sx(w)
            n, how = map_struct(k[0], k[1])
            nb = 0
            if base_off:
                nb, _ = map_struct(k[0], base_off)
            if n is None or nb is None:
                rep['campo: mantido (sem mapa)'] += 1
                notes.append(f'0x{a + 4 * i:X}: campo {k[0]}+0x{k[1]:X} sem mapa (mantido)')
                continue
            imm = n - nb
            if not -0x8000 <= imm < 0x8000:
                sys.exit(f'0x{a + 4 * i:X}: campo fora de faixa')
            rep['campo: ' + how] += 1
            nw[i] = (w & 0xFFFF0000) | (imm & 0xFFFF)
            if i in m and wb[m[i]] >> 26 == op and I5 and I5[m[i]] is not None:
                k5 = access_key(I5[m[i]], wb[m[i]])
                if k5:
                    cross['confere' if k5[1] == n else 'difere'] += 1
        # 0x74CA10 (cria o clone e outros objetos auxiliares) ganhou um parametro no UN5: t1, que o
        # codigo do UN5 zera antes da chamada. O do UN4 nao sabe dele e passava lixo (o clone nascia e
        # sumia sem correr ate o adversario, 28/11). Zera t1 no espaco depois do jal, quando livre.
        for i in range(len(nw) - 1):
            if nw[i] == (3 << 26) | (0x74CA10 >> 2) and nw[i + 1] == 0:
                nw[i + 1] = 0x0000482D  # move $t1, $zero
                rep['chamada: t1 zerado (0x74CA10)'] += 1
        for i, w in enumerate(nw):
            struct.pack_into('<I', code, NEW[a] - A.codigo + 4 * i, w)

    # ---------------------------------------------------------- saída
    os.makedirs(A.saida, exist_ok=True)
    open(os.path.join(A.saida, 'codigo.bin'), 'wb').write(code)
    open(os.path.join(A.saida, 'dados.bin'), 'wb').write(data)
    jan = A.janela or A.saida
    os.makedirs(jan, exist_ok=True)
    win = f'{A.codigo:08X}_{A.nome}'
    open(os.path.join(jan, win + '.bin'), 'wb').write(code)
    open(os.path.join(jan, win + '.txt'), 'w').write(''.join(f'{win}:{NEW[a] - A.codigo:x}\n' for a in PORT))
    if not reloc_code(builder):
        sys.exit('O construtor ficou fora do código traduzido.')
    json.dump({'funcoes': {f'{a:x}': f'{NEW[a]:x}' for a in PORT},
               'pecas': [[f'{A.dados:x}', 'dados.bin'], [f'{A.codigo:x}', 'codigo.bin']],
               'construtor': f'{reloc_code(builder):x}',
               'bloco_em': [f'{x:x}' for x in record_words]},
              open(os.path.join(A.saida, 'portado.json'), 'w'), indent=1)
    lines = [f'Personagem {A.id} do UN4 -> {A.novo_id} no UN5',
             f'código 0x{REG_LO:X}..0x{REG_HI:X} -> 0x{A.codigo:X} ({len(PORT)} funções); dados {len(data)} bytes em 0x{A.dados:X}',
             f'construtor 0x{builder:X} -> 0x{reloc_code(builder):X}', '']
    lines += [f'{k:40s} {v}' for k, v in sorted(rep.items())]
    lines += ['', f'campos conferidos com a versão do UN5: {dict(cross)}', ''] + notes
    open(os.path.join(A.saida, 'relatorio.log'), 'w', encoding='utf-8').write('\n'.join(lines) + '\n')
    log('\n'.join(lines[:3]))
    log(f'Pronto em {time.time() - t0:.0f} s. Detalhes em {os.path.join(A.saida, "relatorio.log")}')


if __name__ == '__main__':
    main()
