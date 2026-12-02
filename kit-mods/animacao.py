#!/usr/bin/env python3
"""Copia animações de um personagem para o arquivo de animações de outro (2???bod1.ccs).

O jogo só procura a animação de um golpe dentro do arquivo do próprio personagem (teste de
01/12: o Kakashi com a animação do Naruto ficou parado). Este script coloca as animações
escolhidas dentro do arquivo de destino; o resto (qual golpe usa qual animação) é a ficha.

Uso:
  python kit-mods/animacao.py --destino extraido/2kkwbod1.ccs --origem extraido/2nrwbod1.ccs \\
         --anim ANM_pnrwkcn30 [--anim ANM_pnrwkcn31 ...] --saida motor-un5/mods/2kkwbod1.ccs

Os .ccs de entrada são os descompactados (cvm.py extrair). A saída já sai compactada como o
jogo guarda (gzip, nome interno <nome>.tmp), pronta para a pasta mods.

Como uma animação fica no arquivo (01/12):
  - a tabela de nomes (seção 0xCCCC0002): arquivos de origem (32 bytes cada) e nomes (30 bytes
    + u16 com o número do arquivo). Tudo no CCS cita os objetos pelo número do nome;
  - cada animação é um bloco: 0xCCCC0A00 (osso desta animação, pai, osso do esqueleto comum
    2cmnbod1), 0xCCCC2000 (pose de cada osso) e por fim 0xCCCC0700 (os quadros-chave: um
    pedaço 0xCCCC01xx por osso, que começa com o número do osso, e 0xCCCCFF01 por quadro);
  - todos os personagens usam o esqueleto comum (OBJ_2cmn00t0 ...), então a animação de um
    serve no outro.
Nada do jogo fica neste arquivo: tudo é lido da SUA cópia na hora.
"""
import argparse, gzip, io, os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ccs import sections as _secoes_estritas  # noqa: E402,F401


def sections(data):
    """Como ccs.sections, mas sem parar num trecho que não segue o padrão (o modelo de alguns
    personagens, como o Shikamaru Shippuden, tem dados fora das seções): procura a próxima
    seção 0xCCCC e continua. Os bytes do meio ficam como estão (montar copia por posição)."""
    p, n = 0, len(data)
    while p + 8 <= n:
        kind, words = struct.unpack_from('<II', data, p)
        if (kind >> 16) == 0xCCCC and p + 8 + words * 4 <= n:
            yield kind, p, data[p + 8:p + 8 + words * 4]
            p += 8 + words * 4
            continue
        p += 4
        while p + 8 <= n:
            kind, words = struct.unpack_from('<II', data, p)
            if (kind >> 16) == 0xCCCC and (kind & 0xFFFF) and p + 8 + words * 4 <= n:
                break
            p += 4

ANIM, OSSO, POSE = 0xCCCC0700, 0xCCCC0A00, 0xCCCC2000


class Ccs:
    def __init__(self, data):
        self.d = bytearray(data)
        self.secs = list(sections(bytes(data)))
        k, self.idx_off, b = self.secs[1]
        if k != 0xCCCC0002:
            sys.exit('Arquivo sem tabela de nomes na segunda seção: não parece um 2???bod1.ccs.')
        nf, nn = struct.unpack_from('<II', b, 0)
        self.files = [b[8 + 32 * i:8 + 32 * i + 32] for i in range(nf)]
        p = 8 + 32 * nf
        self.names = [(b[p + 32 * i:p + 32 * i + 30].split(b'\0')[0], struct.unpack_from('<H', b, p + 32 * i + 30)[0]) for i in range(nn)]

    def nome(self, i):
        return self.names[i] if 0 <= i < len(self.names) else (b'?', 0)

    def bloco(self, anim):
        """Seções da animação 'anim' (do fim da animação anterior até ela)."""
        alvo = [i for i, (n, _) in enumerate(self.names) if n == anim.encode()]
        if not alvo:
            sys.exit(f'{anim} não está neste arquivo.')
        pos = None
        for j, (k, _, b) in enumerate(self.secs):
            if k == ANIM and struct.unpack_from('<I', b, 0)[0] in alvo:
                pos = j
        if pos is None:
            sys.exit(f'{anim} está na tabela de nomes, mas sem animação.')
        ini = max((j for j in range(pos) if self.secs[j][0] == ANIM), default=1) + 1
        return self.secs[ini:pos + 1]


def ids_da_secao(k, b):
    """Posições (em bytes) dos números de nome dentro de uma seção do bloco."""
    if k == OSSO:
        return [0, 4, 8]
    if k == POSE:
        return [0]
    if k == ANIM:
        pos = [0]
        w = struct.unpack_from('<%dI' % (len(b) // 4), b, 0)
        i = 3
        while i + 1 < len(w):
            t, sz = w[i], w[i + 1]
            if t >> 16 != 0xCCCC:
                sys.exit('Animação com formato inesperado (pedaço sem marcador).')
            if (t & 0xFF00) == 0x0100 and sz:
                pos.append(4 * (i + 2))
            i += 2 + sz
        return pos
    sys.exit(f'Seção inesperada no bloco da animação: {k:#x}')


def situacao(src, anim, codigo):
    """Quanto da animação chega no outro personagem:
    'ok'     só o corpo (esqueleto comum; o rastro do golpe, ?kiseki, não conta);
    'clone'  usa também o esqueleto de um clone (2???bsn): o clone não aparece no outro;
    'objeto' usa também uma peça (kunai, arma, efeito): a peça não aparece no outro;
    'nao'    tem um formato que o transplante ainda não conhece: não dá para levar."""
    try:
        usados = set()
        for k, _, b in src.bloco(anim):
            for p in ids_da_secao(k, b):
                fi = src.nome(struct.unpack_from('<I', b, p)[0])[1]
                if fi:  # o arquivo 0 é a pasta raiz (vazio ou \\ps2dev2\...)
                    usados.add(src.files[fi].split(b'\0')[0].lower())
    except SystemExit:
        return 'nao'
    resultado = 'ok'
    for c in usados:
        base = c.replace(b'/', b'\\').rsplit(b'\\', 1)[-1]
        if not c.strip() or b'2cmn' in c or b'\\anm' in c or b'kiseki' in base or base == f'2{codigo}bod1.max'.encode():
            continue
        if b'bsn' in base:
            return 'clone'
        resultado = 'objeto'
    return resultado


def transplantar(dst, src, anim):
    bloco = src.bloco(anim)
    novos_nomes, novos_arquivos, mapa = [], {}, {0: 0}
    comum = {n: i for i, n in enumerate(dst.names)}  # (nome, arquivo) -> número no destino
    # arquivo do esqueleto comum: o mesmo caminho nos dois
    arq_dst = {f.split(b'\0')[0]: i for i, f in enumerate(dst.files)}

    def arquivo_no_destino(fi):
        caminho = src.files[fi].split(b'\0')[0]
        if caminho in arq_dst and b'2cmn' in caminho:
            return arq_dst[caminho]  # esqueleto comum: já existe no destino
        if fi not in novos_arquivos:
            novos_arquivos[fi] = len(dst.files) + len(novos_arquivos)
        return novos_arquivos[fi]

    def mapear(i):
        if i in mapa:
            return mapa[i]
        nome, fi = src.nome(i)
        fd = arquivo_no_destino(fi)
        chave = (nome, fd)
        if fd < len(dst.files) and chave in comum:
            mapa[i] = comum[chave]
        else:
            mapa[i] = len(dst.names) + len(novos_nomes)
            novos_nomes.append(chave)
        return mapa[i]

    saida = bytearray()
    for k, off, b in bloco:
        b = bytearray(b)
        for p in ids_da_secao(k, b):
            struct.pack_into('<I', b, p, mapear(struct.unpack_from('<I', b, p)[0]))
        saida += struct.pack('<II', k, len(b) // 4) + b
    arquivos = [src.files[fi] for fi, _ in sorted(novos_arquivos.items(), key=lambda x: x[1])]
    return saida, arquivos, novos_nomes


def montar(dst, extras_secoes, extras_arquivos, extras_nomes):
    # nova tabela de nomes
    nf, nn = len(dst.files) + len(extras_arquivos), len(dst.names) + len(extras_nomes)
    tab = bytearray(struct.pack('<II', nf, nn))
    for f in dst.files + extras_arquivos:
        tab += f.ljust(32, b'\0')[:32]
    for n, fi in dst.names + extras_nomes:
        tab += n.ljust(30, b'\0')[:30] + struct.pack('<H', fi)
    k, off, b = dst.secs[1]
    antes = bytes(dst.d[:off])
    depois_idx = off + 8 + len(b)
    # o bloco novo entra logo depois da última animação do destino
    ult = max(j for j, (k2, _, _) in enumerate(dst.secs) if k2 == ANIM)
    _, uoff, ub = dst.secs[ult]
    corte = uoff + 8 + len(ub)
    return (antes + struct.pack('<II', 0xCCCC0002, len(tab) // 4) + bytes(tab) + bytes(dst.d[depois_idx:corte]) + bytes(extras_secoes)
            + bytes(dst.d[corte:]))


def compactar(data, nome_interno):
    buf = io.BytesIO()
    with gzip.GzipFile(filename=nome_interno, mode='wb', fileobj=buf, mtime=0) as g:
        g.write(data)
    return buf.getvalue()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--destino', required=True, help='2???bod1.ccs de quem recebe (descompactado)')
    ap.add_argument('--origem', required=True, action='append', help='2???bod1.ccs de onde vem a animação (pode repetir)')
    ap.add_argument('--anim', required=True, action='append', help='nome da animação, ex.: ANM_pnrwkcn30 (pode repetir)')
    ap.add_argument('--saida', required=True, help='arquivo de saída (compactado, para a pasta mods)')
    a = ap.parse_args()

    dst = Ccs(open(a.destino, 'rb').read())
    origens = [Ccs(open(o, 'rb').read()) for o in a.origem]
    secoes, arquivos, nomes = bytearray(), [], []
    for anim in a.anim:
        if any(n == anim.encode() for n, _ in dst.names):
            print(f'{anim}: já está no destino, nada a fazer')
            continue
        src = next((s for s in origens if any(n == anim.encode() for n, _ in s.names)), None)
        if src is None:
            sys.exit(f'{anim} não está em nenhuma origem.')
        # cada animação nova vê as anteriores como parte do destino
        base = Ccs(montar(dst, secoes, arquivos, nomes)) if secoes else dst
        s, f, n = transplantar(base, src, anim)
        secoes += s
        arquivos += f
        nomes += n
        print(f'{anim}: {len(s)} bytes, {len(n)} nome(s) novo(s), {len(f)} arquivo(s) de origem novo(s)')
    data = montar(dst, secoes, arquivos, nomes)
    nome = os.path.splitext(os.path.basename(a.saida))[0] + '.tmp'
    with open(a.saida, 'wb') as f:
        f.write(compactar(data, nome))
    print(f'{a.saida}: {len(data)} bytes ({len(data) - len(dst.d):+d})')


if __name__ == '__main__':
    main()
