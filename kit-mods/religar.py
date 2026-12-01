"""Religação de código entre os executáveis do Ultimate Ninja 4 e do Ultimate Ninja 5 (PAL).

Biblioteca usada pelo portar_codigo.py. Nada do jogo está aqui: tudo é tirado dos
executáveis da SUA cópia na hora.

O que ela descobre, comparando os dois executáveis:
  - funções: qual função do UN5 corresponde a cada função do UN4 (as duas versões foram
    compiladas do mesmo código, com mudanças). Começa pelas que são idênticas na mesma
    ordem, completa por semelhança e corrige pelo grafo de chamadas: se duas funções
    correspondem, as chamadas alinhadas dentro delas também correspondem;
  - dados: endereços (lui/addiu) e variáveis do gp que se correspondem;
  - campos: o deslocamento de cada campo das estruturas (o lutador e as que se chega a
    partir dele), seguindo de onde veio cada registrador dentro da função.
"""
import bisect, collections, difflib, hashlib, struct

TEXT, HDR = 0x100000, 0x180
UN4_FIGHTERS, UN5_FIGHTERS = 0x579530, 0x5AC8C0
LOADST = {0x20, 0x21, 0x23, 0x24, 0x25, 0x27, 0x28, 0x29, 0x2b, 0x31, 0x39, 0x37, 0x3f, 0x1e, 0x1f, 0x35, 0x3d, 0x1a, 0x1b}
MEMOPS = LOADST | {0x09, 0x19}
BR_I = {1, 4, 5, 6, 7, 0x14, 0x15, 0x16, 0x17}


def sx(v):
    return ((v & 0xFFFF) ^ 0x8000) - 0x8000


class Elf:
    def __init__(self, path):
        self.D = open(path, 'rb').read()
        self.base = TEXT
        n = (len(self.D) - HDR) // 4
        self.W = list(struct.unpack_from('<%dI' % n, self.D, HDR))
        self.end = self.base + 4 * n
        m = 0
        for w in self.W:
            if w >> 26 == 3:
                t = (w & 0x3FFFFFF) << 2
                if t < 0x600000:
                    m = max(m, t)
        self.te = m + 0x400  # fim do código
        # o gp vem do início do programa: lui a0 / addiu a0 / move gp, a0
        self.gp = None
        hi = lo = None
        for k in range(0x100):
            w = self.w(TEXT + 4 * k)
            if w >> 16 == 0x3C04:
                hi = (w & 0xFFFF) << 16
            elif w >> 16 == 0x2484:
                lo = sx(w)
            elif w == 0x0080E025 and hi is not None and lo is not None:  # move gp, a0
                self.gp = hi + lo
                break
        if self.gp is None:
            raise SystemExit('Não achei o gp no início do executável.')

    def w(self, a):
        return self.W[(a - self.base) >> 2]

    def has(self, a):
        return self.base <= a < self.end

    def words(self, a, n):
        i = (a - self.base) >> 2
        return self.W[i:i + n]

    def raw(self, a, n):
        o = a - self.base + HDR
        return self.D[o:o + n]

    def cstr(self, a):
        if not self.has(a):
            return None
        o = a - self.base + HDR
        e = self.D.find(b'\0', o)
        return self.D[o:e] if e >= 0 else None

    def code(self, v):
        return self.base <= v < self.te and v % 4 == 0

    def functions(self):
        s = set()
        for i, w in enumerate(self.W):
            a = self.base + 4 * i
            if w >> 26 == 3:
                t = (w & 0x3FFFFFF) << 2
                if self.base <= t < self.te:
                    s.add(t)
            elif a < self.te and (w >> 16) == 0x27BD and (w & 0x8000):
                s.add(a)
            elif a >= self.te and self.base <= w < self.te and w % 4 == 0:
                p = self.w(w - 8) if w - 8 >= self.base else 0
                if p == 0x03E00008 or (self.w(w) >> 16) == 0x27BD:
                    s.add(w)
        s = sorted(x for x in s if x < self.te)
        return {a: ((s[i + 1] if i + 1 < len(s) else self.te) - a) // 4 for i, a in enumerate(s)}


def tok(w):
    """instrução sem registradores nem imediatos: o que sobra é a forma do código"""
    op = w >> 26
    if w == 0:
        return 0
    if op == 0:
        return ('R', w & 0x3F)
    if op in (2, 3):
        return ('J', op)
    if op == 0x0F:
        return ('LUI',)
    if op in LOADST:
        return ('L', op)
    if op == 0x1C:
        return ('M', w & 0x3F)
    if op in (0x10, 0x11, 0x12, 0x13):
        return ('C', op, (w >> 21) & 31)
    return ('I', op)


def _grams(t, n=5):
    return set(hash(tuple(t[i:i + n])) for i in range(max(0, len(t) - n + 1)))


# ---------------------------------------------------------------- fluxo de registradores
# Etiquetas: 'THIS' (a0 na entrada), 'SP', 'GP', ('HI', valor, origem) depois de um lui,
# ('D', endereço) endereço completo, ('K', n) constante, ('A', base, k) base + k,
# ('L', base, k) palavra lida de base + k, ('M', endereço) palavra lida de um endereço fixo,
# ('RET', função) o que uma função devolveu. Pilha: ('S', k) guarda a etiqueta salva em sp+k.
class Flow:
    def __init__(self):
        self.origin = 0

    def step(self, st, w):
        st = dict(st)
        op = w >> 26
        rs, rt, rd, imm = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31, w & 0xFFFF

        def g(r):
            return 'ZERO' if r == 0 else st.get(r)
        if w == 0:
            return st
        if op == 0:
            f = w & 0x3F
            if f in (0x2D, 0x25, 0x21) and (rt == 0 or rs == 0):
                v = g(rs if rt == 0 else rt)
                if v is None or v == 'ZERO':
                    st.pop(rd, None)
                else:
                    st[rd] = v
            elif f in (8, 9):
                if f == 9:
                    st.pop(31, None)
            elif f in (0x18, 0x19, 0x1A, 0x1B):
                pass
            else:
                st.pop(rd, None)
        elif op == 0x0F:
            st[rt] = ('HI', imm << 16, self.origin)
        elif op in (9, 0x19):
            v = g(rs)
            if isinstance(v, tuple) and v[0] == 'HI':
                st[rt] = ('D', (v[1] + sx(imm)) & 0xFFFFFFFF)
            elif v == 'ZERO':
                st[rt] = ('K', sx(imm))
            elif v is not None and not (isinstance(v, tuple) and v[0] in ('K', 'D')):
                st[rt] = ('A', v[1], v[2] + sx(imm)) if isinstance(v, tuple) and v[0] == 'A' else ('A', v, sx(imm))
            else:
                st.pop(rt, None)
        elif op in (0x23, 0x37, 0x27) and g(rs) == 'SP':
            v = st.get(('S', sx(imm)))
            if v is not None:
                st[rt] = v
            else:
                st.pop(rt, None)
        elif op in (0x2B, 0x3F) and g(rs) == 'SP':
            v = g(rt)
            if v is not None and v != 'ZERO':
                st[('S', sx(imm))] = v
            else:
                st.pop(('S', sx(imm)), None)
        elif op in (0x23, 0x37, 0x27):
            v = g(rs)
            if v is None:
                st.pop(rt, None)
            elif isinstance(v, tuple) and v[0] in ('HI', 'D'):
                st[rt] = ('M', (v[1] + sx(imm)) & 0xFFFFFFFF)
            elif isinstance(v, tuple) and v[0] == 'A':
                st[rt] = ('L', v[1], v[2] + sx(imm))
            else:
                st[rt] = ('L', v, sx(imm))
        elif op == 3:
            for r in (1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 31):
                st.pop(r, None)
            st[2] = ('RET', (w & 0x3FFFFFF) << 2)
        elif op in (0x20, 0x21, 0x24, 0x25, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x1A, 0x1B, 0x1E):
            st.pop(rt, None)
        elif op in (0x10, 0x11, 0x12, 0x13):
            if (op == 0x11 and rs in (0, 1, 2)) or (op == 0x10 and rs == 0):
                st.pop(rt, None)
        elif op == 0x1C:
            st.pop(rd, None)
        return st

    @staticmethod
    def succs(ws, i, base):
        w = ws[i]
        op = w >> 26
        if op in BR_I or (op == 0x11 and ((w >> 21) & 31) == 8):
            t = i + 1 + sx(w)
            if op in (0x14, 0x15, 0x16, 0x17):
                return ([i + 1, t] if 0 <= t < len(ws) else [i + 1]), True
            return ([i + 2, t] if 0 <= t < len(ws) else [i + 2]), True
        if op == 2:
            t = ((w & 0x3FFFFFF) << 2) | (base & 0xF0000000)
            return ([(t - base) // 4] if base <= t < base + 4 * len(ws) else []), True
        if op == 0 and (w & 0x3F) == 8:
            return [], True
        return [i + 1], False

    def run(self, ws, base, entry):
        N = len(ws)
        IN = [None] * N
        IN[0] = dict(entry)
        work = [0]

        def push(s, v):
            if s < 0 or s >= N:
                return
            if IN[s] is None:
                IN[s] = dict(v)
                work.append(s)
            else:
                m = {k: x for k, x in IN[s].items() if v.get(k) == x}
                if len(m) != len(IN[s]):
                    IN[s] = m
                    work.append(s)
        n = 0
        while work and n < 400000:
            n += 1
            i = work.pop()
            if IN[i] is None:
                continue
            if (ws[i] >> 26) == 3 and i + 1 < N:
                # jal: o atraso roda antes da chamada
                if IN[i + 1] is None:
                    IN[i + 1] = dict(IN[i])
                self.origin = i + 1
                st = self.step(IN[i], ws[i + 1])
                self.origin = i
                push(i + 2, self.step(st, ws[i]))
                continue
            self.origin = i
            st = self.step(IN[i], ws[i])
            ss, isbr = self.succs(ws, i, base)
            if isbr and i + 1 < N:
                if IN[i + 1] is None:
                    IN[i + 1] = dict(st)
                self.origin = i + 1
                st2 = self.step(st, ws[i + 1])
                likely = (ws[i] >> 26) in (0x14, 0x15, 0x16, 0x17)
                for s in ss:
                    if s == i + 1:
                        if likely:
                            push(s, st)
                    else:
                        push(s, st2)
            else:
                for s in ss:
                    push(s, st)
        return IN


def access_key(st, w):
    """(estrutura, deslocamento) de um acesso à memória, pela etiqueta do registrador base"""
    rs = (w >> 21) & 31
    v = 'ZERO' if rs == 0 else st.get(rs)
    o = sx(w)
    if v is None:
        return None
    if isinstance(v, tuple) and v[0] == 'A':
        return (v[1], v[2] + o)
    if isinstance(v, tuple) and v[0] in ('HI', 'D'):
        return ('ABS', (v[1] + o) & 0xFFFFFFFF)
    return (v, o)


# ---------------------------------------------------------------- religação
class Religador:
    def __init__(self, un4, un5, log=print):
        self.log = log
        self.E4, self.E5 = Elf(un4), Elf(un5)
        self.L4, self.L5 = self.E4.functions(), self.E5.functions()
        self._t4, self._t5, self._fl, self._votes = {}, {}, {}, {}
        self.flow = Flow()

    def T4(self, a):
        if a not in self._t4:
            self._t4[a] = [tok(w) for w in self.E4.words(a, self.L4[a])]
        return self._t4[a]

    def T5(self, b):
        if b not in self._t5:
            self._t5[b] = [tok(w) for w in self.E5.words(b, self.L5[b])]
        return self._t5[b]

    def align(self, a, b, la=None):
        """pares de instruções (i do UN4, j do UN5) alinhadas entre duas funções"""
        ta = self.T4(a) if la is None else [tok(w) for w in self.E4.words(a, la)]
        s = difflib.SequenceMatcher(None, ta, self.T5(b), autojunk=False)
        m = []
        for tg, i1, i2, j1, j2 in s.get_opcodes():
            if tg == 'equal' or (tg == 'replace' and i2 - i1 == j2 - j1):
                m += list(zip(range(i1, i2), range(j1, j2)))
        return m

    def flow_of(self, E, a, n):
        k = (id(E), a, n)
        if k not in self._fl:
            self._fl[k] = self.flow.run(E.words(a, n), a, {4: 'THIS', 29: 'SP', 28: 'GP'})
        return self._fl[k]

    # ---- funções
    def match(self):
        E4, E5, L4, L5 = self.E4, self.E5, self.L4, self.L5
        A4, A5 = sorted(L4), sorted(L5)
        h = lambda t: hashlib.md5(repr(t).encode()).hexdigest()
        H4 = [h(self.T4(a)) for a in A4]
        H5 = [h(self.T5(b)) for b in A5]
        pairs = {}
        for tg, i1, i2, j1, j2 in difflib.SequenceMatcher(None, H4, H5, autojunk=False).get_opcodes():
            if tg == 'equal':
                for i, j in zip(range(i1, i2), range(j1, j2)):
                    pairs[A4[i]] = A5[j]
        self.log(f'  funções idênticas na mesma ordem: {len(pairs)} de {len(A4)}')
        idx4 = {a: i for i, a in enumerate(A4)}
        idx5 = {b: j for j, b in enumerate(A5)}
        for _ in range(3):
            anc = sorted((idx4[a], idx5[b]) for a, b in pairs.items())
            ai = [x for x, _ in anc]
            used = set(pairs.values())
            added = 0
            for i, a in enumerate(A4):
                if a in pairs:
                    continue
                t = self.T4(a)
                k = bisect.bisect_left(ai, i)
                lo = anc[k - 1][1] + 1 if k > 0 else 0
                hi = min(anc[k][1] if k < len(anc) else len(A5), lo + 80)
                best = None
                for j in range(lo, min(hi, len(A5))):
                    b = A5[j]
                    if b in used:
                        continue
                    u = self.T5(b)
                    if abs(len(u) - len(t)) > max(4, len(t) // 3):
                        continue
                    s = difflib.SequenceMatcher(None, t, u, autojunk=False)
                    if s.real_quick_ratio() < 0.72 or s.quick_ratio() < 0.72:
                        continue
                    r = s.ratio()
                    if not best or r > best[0]:
                        best = (r, b)
                if best and best[0] >= 0.72 and (len(t) >= 4 or best[0] == 1.0):
                    pairs[a] = best[1]
                    used.add(best[1])
                    added += 1
            if not added:
                break
        # por semelhança, em qualquer lugar (só usado onde o grafo de chamadas não decidir)
        inv = collections.defaultdict(list)
        G5 = {}
        for b in A5:
            g = _grams(self.T5(b))
            G5[b] = g
            for x in g:
                inv[x].append(b)
        used = set(pairs.values())
        fuzzy = {}
        for a in A4:
            if a in pairs or len(self.T4(a)) < 6:
                continue
            cnt = collections.Counter()
            for x in _grams(self.T4(a)):
                l = inv.get(x)
                if l and len(l) <= 25:
                    for b in l:
                        cnt[b] += 1
            best = None
            for b, _ in cnt.most_common(8):
                if b in used:
                    continue
                s = difflib.SequenceMatcher(None, self.T4(a), self.T5(b), autojunk=False)
                if s.quick_ratio() < 0.6:
                    continue
                r = s.ratio()
                if not best or r > best[0]:
                    best = (r, b)
            if best and best[0] >= 0.7:
                fuzzy[a] = best[1]
        # âncoras: a tabela de lutadores (mesmos números nos dois jogos)
        b4 = [E4.w(UN4_FIGHTERS + 8 * i) for i in range(100)]
        b5 = [E5.w(UN5_FIGHTERS + 8 * i) for i in range(100)]
        n4, n5 = collections.Counter(b4), collections.Counter(b5)
        fixed = set()
        for x, y in zip(b4, b5):
            if x in L4 and y in L5 and n4[x] == 1 and n5[y] == 1:
                pairs[x] = y
                fixed.add(x)
        self.pairs = pairs
        self._propagate(fixed)
        used = set(pairs.values())
        for a, b in fuzzy.items():
            if a not in pairs and b not in used:
                pairs[a] = b
                used.add(b)
        self._propagate(fixed)
        self.log(f'  funções com par: {len(pairs)}; dados com par: {len(self.DMAP)}; gp: {len(self.GMAP)}')

    def _votes_for(self, a, b):
        if (a, b) in self._votes:
            return self._votes[(a, b)]
        wa, wb = self.E4.words(a, self.L4[a]), self.E5.words(b, self.L5[b])
        cv, dv, gv = [], [], []
        m = self.align(a, b)
        mj = dict(m)
        for i, j in m:
            x, y = wa[i], wb[j]
            if x >> 26 == 3 and y >> 26 == 3:
                cv.append(((x & 0x3FFFFFF) << 2, (y & 0x3FFFFFF) << 2))
            elif x >> 26 == 0x0F and y >> 26 == 0x0F:
                rx, ry = (x >> 16) & 31, (y >> 16) & 31
                for k in range(1, 10):
                    if i + k >= len(wa) or (i + k) not in mj:
                        break
                    u, v = wa[i + k], wb[mj[i + k]]
                    if (u >> 21) & 31 == rx and (v >> 21) & 31 == ry and u >> 26 == v >> 26 and u >> 26 not in (0, 0x0F, 2, 3):
                        dv.append((((x & 0xFFFF) << 16) + sx(u) & 0xFFFFFFFF, ((y & 0xFFFF) << 16) + sx(v) & 0xFFFFFFFF))
                        break
            elif x >> 26 == y >> 26 and ((x >> 21) & 31) == 28 and ((y >> 21) & 31) == 28 and x >> 26 != 0:
                gv.append((sx(x), sx(y)))
        self._votes[(a, b)] = (cv, dv, gv)
        return cv, dv, gv

    def _propagate(self, fixed):
        E4, E5, pairs = self.E4, self.E5, self.pairs
        for _ in range(40):
            CV = collections.defaultdict(collections.Counter)
            DV = collections.defaultdict(collections.Counter)
            GV = collections.defaultdict(collections.Counter)
            for a, b in list(pairs.items()):
                if a in self.L4 and b in self.L5:
                    cv, dv, gv = self._votes_for(a, b)
                    for x, y in cv:
                        CV[x][y] += 1
                    for x, y in dv:
                        DV[x][y] += 1
                    for x, y in gv:
                        GV[x][y] += 1
            # tabelas de funções (vtables) que correspondem
            VT = collections.defaultdict(collections.Counter)
            for x, c in DV.items():
                y, _ = c.most_common(1)[0]
                if not (E4.has(x) and E5.has(y)) or x < E4.te or y < E5.te:
                    continue
                for k in range(64):
                    p = E4.w(x + 4 * k) if E4.has(x + 4 * k) else 0
                    q = E5.w(y + 4 * k) if E5.has(y + 4 * k) else 0
                    if E4.code(p) and E5.code(q):
                        VT[p][q] += 1
                    elif (p == 0 and q == 0) or (0x500000 < p < 0x700000 and 0x500000 < q < 0x700000):
                        continue
                    else:
                        break
            new = fix = 0
            for src in (CV, VT):
                for x, c in src.items():
                    y, n = c.most_common(1)[0]
                    tot = sum(c.values())
                    if n / tot < 0.6 or x in fixed:
                        continue
                    if x not in pairs:
                        pairs[x] = y
                        new += 1
                    elif pairs[x] != y and n >= 2 and n / tot >= 0.75:
                        pairs[x] = y
                        fix += 1
            if not new and not fix:
                break
        self.DMAP = {x: c.most_common(1)[0][0] for x, c in DV.items() if c.most_common(1)[0][1] / sum(c.values()) >= 0.6}
        self.GMAP = {x: c.most_common(1)[0][0] for x, c in GV.items() if c.most_common(1)[0][1] / sum(c.values()) >= 0.6}

    # ---- campos das estruturas
    def struct_votes(self, a, la, b, SV):
        wa, wb = self.E4.words(a, la), self.E5.words(b, self.L5[b])
        I4, I5 = self.flow_of(self.E4, a, la), self.flow_of(self.E5, b, self.L5[b])
        for i, j in self.align(a, b, la):
            x, y = wa[i], wb[j]
            op = x >> 26
            if op != y >> 26 or op not in MEMOPS or I4[i] is None or I5[j] is None:
                continue
            k4, k5 = access_key(I4[i], x), access_key(I5[j], y)
            if not k4 or not k5 or k4[0] in ('SP', 'ABS') or k5[0] in ('SP', 'ABS'):
                continue
            SV[k4[0]][k4[1]][(k5[0], k5[1])] += 1

    def fighter_methods(self):
        """construtores dos lutadores e as funções das tabelas virtuais deles (UN4)"""
        E4, L4 = self.E4, self.L4
        M = set()
        for i in range(100):
            b = E4.w(UN4_FIGHTERS + 8 * i)
            if b not in L4:
                continue
            j = [(w & 0x3FFFFFF) << 2 for w in E4.words(b, L4[b]) if w >> 26 == 3]
            if len(j) < 2 or j[1] not in L4:
                continue
            c = j[1]
            M.add(c)
            for vt in vtables_of_ctor(E4, c, L4[c]):
                for k in range(-4, 160):
                    w = E4.w(vt + 4 * k)
                    if E4.code(w):
                        M.add(w)
                    elif w == 0 or 0x500000 <= w < 0x700000:
                        continue
                    else:
                        break
        return M


def vtables_of_ctor(E, ctor, n):
    hi, out = {}, []
    for w in E.words(ctor, n):
        op = w >> 26
        if op == 0x0F:
            hi[(w >> 16) & 31] = (w & 0xFFFF) << 16
        elif op == 9 and isinstance(hi.get((w >> 21) & 31), int):
            hi[(w >> 16) & 31] = ('v', (hi[(w >> 21) & 31] + sx(w)) & 0xFFFFFFFF)
        elif op == 0x2B and (w & 0xFFFF) == 0x50:
            v = hi.get((w >> 16) & 31)
            if isinstance(v, tuple):
                out.append(v[1])
    return out


def refs_of(E, a, n):
    """chamadas e endereços de dados (lui + parte baixa) usados por uma função"""
    calls, data, hi = set(), set(), {}
    for w in E.words(a, n):
        op = w >> 26
        if op in (2, 3):
            t = (w & 0x3FFFFFF) << 2
            if op == 3 or not (a <= t < a + 4 * n):
                calls.add(t)
        elif op == 0x0F:
            hi[(w >> 16) & 31] = (w & 0xFFFF) << 16
        elif op in (9, 0x19, 0x23, 0x2B, 0x31, 0x39, 0x20, 0x24, 0x21, 0x25, 0x37, 0x3F, 0x28, 0x29) and ((w >> 21) & 31) in hi:
            data.add((hi[(w >> 21) & 31] + sx(w)) & 0xFFFFFFFF)
            if op in (9, 0x19):
                hi.pop((w >> 21) & 31, None)
    return calls, data


def reach(E, L, roots):
    """funções alcançadas a partir de roots (chamadas e tabelas de funções nos dados)"""
    seen, dseen, stack = set(), set(), list(roots)
    while stack:
        f = stack.pop()
        if f in seen or f not in L:
            continue
        seen.add(f)
        c, d = refs_of(E, f, L[f])
        stack.extend(c)
        for x in d:
            if x >= E.te and x not in dseen:
                dseen.add(x)
                for k in range(64):
                    if not E.has(x + 4 * k):
                        break
                    p = E.w(x + 4 * k)
                    if p in L:
                        stack.append(p)
                    elif p == 0 or 0x400000 <= p < 0x700000:
                        continue
                    else:
                        break
    return seen


def block_code(E, L, blk, depth=2, size=0xE0):
    """funções apontadas pela ficha do lutador e pelas tabelas dela"""
    out, seen = set(), set()

    def scan(x, n, d):
        if (x, d) in seen:
            return
        seen.add((x, d))
        for k in range(n // 4):
            if not E.has(x + 4 * k):
                break
            p = E.w(x + 4 * k)
            if p in L:
                out.add(p)
            elif d > 0 and E.te <= p < 0x700000 and p % 4 == 0:
                scan(p, 0x100, d - 1)
    scan(blk, size, depth)
    return out
