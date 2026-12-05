"""Ler, cortar e emendar uma animacao CCS (secao 0xCCCC0700) quadro a quadro.
Usado pelo laboratorio.py (edicoes "ANM_x=ANM_a[0-5]+ANM_b[3-13]" da receita). Testado no jogo em
03/12 (testes 5a e 5b do estudio de golpes): corte e emenda andam sem tremer.
Formato (decifrado em 02/12, cobre os ossos do corpo):
  cabecalho: id do nome, numero de quadros (N), palavras que seguem
  0xCCCCFF01 [0] ; trilhas 0xCCCC0102 [objeto, flags, ...] ; 0xCCCCFF01 [1..N-1] e [0xFFFFFFFF]
  flags: posicao 1 = fixa (3 floats) / 2 = por quadro (n, n x [quadro,x,y,z])
         rotacao 8 = fixa (3 floats, graus) / 0x20 = por quadro (n, n x [quadro,qx,qy,qz,qw]; 0x2000000 = quaternio)
         escala 0x40 = fixa (3 floats) / 0x100 = por quadro (n, n x [quadro,x,y,z])"""
import math, struct

def u(b, p): return struct.unpack_from('<I', b, p)[0]

def ler(body):
    nome, ult, _ = struct.unpack_from('<3I', body, 0)
    trilhas, extras, p, fim = [], [], 12, 0xFFFFFFFF
    while p + 8 <= len(body):
        w, n = struct.unpack_from('<II', body, p)
        if w >> 16 != 0xCCCC:
            p += 4; continue
        c = body[p + 8:p + 8 + 4 * n]
        if w == 0xCCCC0102:
            t = decifrar(c)
            trilhas.append(t if t is not None else {'obj': u(c, 0), 'raw': (w, c)})
        elif w != 0xCCCCFF01:
            trilhas.append({'obj': None, 'raw': (w, c)})
        else:
            fim = u(c, 0)
        p += 8 + 4 * n
    # o ultimo marcador: 0xFFFFFFFF (para no fim) ou 0xFFFFFFFE (volta ao comeco)
    return {'nome': nome, 'ult': ult, 'trilhas': trilhas, 'extras': extras, 'fim': fim}

def decifrar(c):
    obj, fl = struct.unpack_from('<2I', c, 0)
    q, t = 8, {'obj': obj, 'fl': fl}
    def fixo():
        nonlocal q
        v = list(struct.unpack_from('<3f', c, q)); q += 12; return v
    def chaves(st):
        nonlocal q
        n = u(c, q); q += 4; ks = []
        for _ in range(n):
            f = u(c, q); ks.append([f] + list(struct.unpack_from(f'<{st}f', c, q + 4))); q += 4 + 4 * st
        return ks
    try:
        for nome, cf, ck, st in (('pos', 1, 2, 3), ('rot', 8, 0x20, 4), ('esc', 0x40, 0x100, 3)):
            if fl & cf: t[nome] = ('fixo', fixo())
            elif fl & ck: t[nome] = ('chaves', chaves(st))
    except struct.error:
        return None
    if q != len(c) or fl & ~0x200016B: return None  # outra coisa (efeito, opacidade...): fica como esta
    return t

def euler_quat(v):
    # graus, ordem X depois Y depois Z (conferido no teste 5b)
    x, y, z = (math.radians(a) / 2 for a in v)
    cx, sx, cy, sy, cz, sz = math.cos(x), math.sin(x), math.cos(y), math.sin(y), math.cos(z), math.sin(z)
    return [sx * cy * cz - cx * sy * sz, cx * sy * cz + sx * cy * sz, cx * cy * sz - sx * sy * cz, cx * cy * cz + sx * sy * sz]

def escrever(a):
    out = []
    def sec(w, data): out.append(struct.pack('<II', w, len(data) // 4) + data)
    sec(0xCCCCFF01, struct.pack('<I', 0))
    for t in a['trilhas']:
        if 'raw' in t:
            sec(*t['raw']); continue
        fl, d = 0, b''
        for nome, cf, ck, st in (('pos', 1, 2, 3), ('rot', 8, 0x20, 4), ('esc', 0x40, 0x100, 3)):
            if nome not in t: continue
            tipo, v = t[nome]
            if tipo == 'fixo':
                fl |= cf; d += struct.pack('<3f', *v)
            else:
                fl |= ck | (0x2000000 if nome == 'rot' else 0)
                d += struct.pack('<I', len(v)) + b''.join(struct.pack(f'<I{st}f', k[0], *k[1:]) for k in v)
        sec(0xCCCC0102, struct.pack('<2I', t['obj'], fl) + d)
    for w, c in a['extras']: sec(w, c)
    for f in range(1, a['ult']): sec(0xCCCCFF01, struct.pack('<I', f))
    sec(0xCCCCFF01, struct.pack('<I', a.get('fim', 0xFFFFFFFF)))
    corpo = b''.join(out)
    return struct.pack('<3I', a['nome'], a['ult'], len(corpo) // 4) + corpo

def _trecho(t, nome, ini, fim, desloc):
    tipo, v = t[nome]
    if tipo == 'fixo': return None
    ks = [[k[0] - ini + desloc] + k[1:] for k in v if ini <= k[0] <= fim]
    if not ks:  # nenhuma chave no trecho: a ultima antes dele
        antes = [k for k in v if k[0] < ini] or v[:1]
        ks = [[desloc] + antes[-1][1:]]
    return ks

def cortar(a, ini, fim):
    fim = min(fim, a['ult'] - 1)
    b = {'nome': a['nome'], 'ult': fim - ini + 1, 'trilhas': [], 'extras': a['extras'], 'fim': 0xFFFFFFFF}
    for t in a['trilhas']:
        n = dict(t)
        if 'raw' in t:
            b['trilhas'].append(n); continue
        for nome in ('pos', 'rot', 'esc'):
            if nome in t and t[nome][0] == 'chaves': n[nome] = ('chaves', _trecho(t, nome, ini, fim, 0))
        b['trilhas'].append(n)
    return b

def _como_chaves(t, nome, ini, fim, desloc):
    tipo, v = t[nome]
    if tipo == 'chaves': return _trecho(t, nome, ini, fim, desloc)
    val = euler_quat(v) if nome == 'rot' else v
    return [[desloc] + list(val)]

def _ate_o_fim(ks, ultimo):
    """chaves ate o ultimo quadro: segura a ultima pose (o jogo le uma chave por quadro)"""
    if ks and ks[-1][0] < ultimo: ks = ks + [[ultimo] + ks[-1][1:]]
    return ks

def emendar(a, a0, a1, b, b0, b1, nome_a=None, nome_b=None):
    """quadros a0..a1 de a e depois b0..b1 de b. Os ossos casam pelo NOME (cada animacao tem os seus
    numeros de objeto: 'OBJ_2cmn00t0 pelvis' e 2370 numa e 2422 noutra). Osso que so existe em a
    segura a ultima pose."""
    nome_a = nome_a or (lambda o: o)
    nome_b = nome_b or (lambda o: o)
    a1, b1 = min(a1, a['ult'] - 1), min(b1, b['ult'] - 1)
    n1 = a1 - a0 + 1
    r = {'nome': a['nome'], 'ult': n1 + (b1 - b0 + 1), 'trilhas': [], 'extras': a['extras'], 'convertidos': 0, 'fim': 0xFFFFFFFF}
    tb = {nome_b(t['obj']): t for t in b['trilhas'] if 'raw' not in t}
    for t in a['trilhas']:
        if 'raw' in t:
            r['trilhas'].append(t); continue
        o = tb.get(nome_a(t['obj']))
        n = {'obj': t['obj'], 'fl': t['fl']}
        for nome in ('pos', 'rot', 'esc'):
            if nome not in t and (not o or nome not in o): continue
            if o and nome in t and nome in o and (t[nome][0] == 'chaves' or o[nome][0] == 'chaves'):
                if t[nome][0] != o[nome][0] and nome == 'rot': r['convertidos'] += 1
                n[nome] = ('chaves', _ate_o_fim(_como_chaves(t, nome, a0, a1, 0) + _como_chaves(o, nome, b0, b1, n1), r['ult'] - 1))
                r['casados'] = r.get('casados', 0) + 1
                if nome == 'rot':  # q e -q sao a mesma rotacao: sem trocar de sinal na emenda (giro pelo lado longo)
                    ks = n[nome][1]
                    for i in range(1, len(ks)):
                        if sum(x * y for x, y in zip(ks[i - 1][1:], ks[i][1:])) < 0:
                            ks[i] = [ks[i][0]] + [-x for x in ks[i][1:]]
            elif nome in t:
                n[nome] = t[nome] if t[nome][0] == 'fixo' else ('chaves', _ate_o_fim(_trecho(t, nome, a0, a1, 0), r['ult'] - 1))
        r['trilhas'].append(n)
    return r


def _sinal_continuo(ks):
    """q e -q sao a mesma rotacao: sem trocar de sinal entre chaves (senao o osso gira pelo lado longo)"""
    for i in range(1, len(ks)):
        if sum(x * y for x, y in zip(ks[i - 1][1:], ks[i][1:])) < 0:
            ks[i] = [ks[i][0]] + [-x for x in ks[i][1:]]
    return ks


def compor(alvo, nome_alvo, partes):
    """Animacao nova no lugar de 'alvo' (mesmos ossos e numeros de objeto do alvo), feita de pedacos:
    partes = [(animacao, nome_do_objeto, primeiro_quadro, ultimo_quadro), ...], em sequencia.
    Os ossos casam pelo NOME. Osso que falta num pedaco segura a ultima pose (ou a pose do alvo)."""
    trechos = []
    for a, nf, i0, i1 in partes:
        i1 = min(i1, a['ult'] - 1)
        i0 = max(0, min(i0, i1))
        trechos.append((a, {nf(t['obj']): t for t in a['trilhas'] if 'raw' not in t}, i0, i1))
    total = sum(i1 - i0 + 1 for _, _, i0, i1 in trechos)
    r = {'nome': alvo['nome'], 'ult': total, 'trilhas': [], 'extras': alvo['extras'], 'fim': 0xFFFFFFFF}
    for t in alvo['trilhas']:
        if 'raw' in t:
            r['trilhas'].append(t)
            continue
        nome = nome_alvo(t['obj'])
        n = {'obj': t['obj'], 'fl': t['fl']}
        for campo in ('pos', 'rot', 'esc'):
            # o mesmo valor fixo em todos os pedacos: continua fixo (sem converter graus em quaternio)
            fixos = [m[nome][campo] for _, m, _, _ in trechos if nome in m and campo in m[nome]]
            if fixos and len(fixos) == len(trechos) and all(f[0] == 'fixo' and all(abs(x - y) < 1e-3 for x, y in zip(f[1], fixos[0][1])) for f in fixos):
                n[campo] = fixos[0]
                continue
            chaves, desloc, achou = [], 0, False
            for a, mapa, i0, i1 in trechos:
                o = mapa.get(nome)
                if o is not None and campo in o:
                    chaves += _como_chaves(o, campo, i0, i1, desloc)
                    achou = True
                elif chaves:
                    chaves.append([desloc] + chaves[-1][1:])
                elif campo in t:
                    chaves += _como_chaves(t, campo, 0, 0, desloc)
                desloc += i1 - i0 + 1
            if not achou:
                if campo in t:
                    n[campo] = t[campo]
                continue
            # uma chave por quadro no maximo, em ordem
            limpo = {}
            for k in chaves:
                limpo[k[0]] = k
            chaves = [limpo[f] for f in sorted(limpo)]
            if campo == 'rot':
                chaves = _sinal_continuo(chaves)
            n[campo] = ('chaves', _ate_o_fim(chaves, total - 1))
        r['trilhas'].append(n)
    return r
