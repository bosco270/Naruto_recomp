#!/usr/bin/env python3
"""Laboratório de golpes: monta os arquivos de animação dos personagens com golpes de outros.

A receita fica em motor-un5/mods/laboratorio.txt, uma linha por personagem que recebe:

    kkw: ANM_pnrwkcn10 ANM_pnrwkca40
    # comentário

(o código de 3 letras de quem recebe, dois-pontos, e os nomes das animações; o dono de cada
animação sai do próprio nome: ANM_pNRWxxxx = Naruto Shippuden). Na luta, o painel (F1) mostra
essas animações na coluna "Animação" de cada golpe.

Roda sozinho no começo do gravar-sessao.bat e só refaz os arquivos quando a receita muda
(mods/laboratorio.feito guarda a receita da última montagem). Na mão:
  python kit-mods/laboratorio.py motor-un5/mods "dump_iso/SUA.iso"

Lê os arquivos da SUA ISO; nada do jogo fica neste script.
"""
import hashlib, os, re, struct, sys, zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from animacao import Ccs, transplantar, montar, compactar  # noqa: E402
from cvm import iso_files, SECTOR  # noqa: E402


def ler_receita(caminho):
    receita = {}
    for n, linha in enumerate(open(caminho, encoding='utf-8', errors='replace'), 1):
        linha = linha.split('#', 1)[0].strip()
        if not linha:
            continue
        m = re.match(r'^([0-9a-zA-Z]{3})\s*:\s*(.*)$', linha)
        if not m:
            sys.exit(f'laboratorio.txt linha {n}: use "kkw: ANM_pnrwkcn10 ..."')
        anims = m.group(2).split()
        for a in anims:
            if not re.match(r'^ANM_p[0-9a-z]{3}\w+$', a):
                sys.exit(f'laboratorio.txt linha {n}: "{a}" não parece um nome de animação (ANM_pXXX...)')
        receita.setdefault(m.group(1).lower(), []).extend(anims)
    return receita


def arquivos_da_iso(iso, quero):
    """{nome: dados} dos 2???bod1 pedidos, lendo só o cabeçalho de cada gzip até achar o nome."""
    with open(iso, 'rb') as f:
        files = iso_files(f)
        if '/DATA/DATA.CVM' not in files:
            sys.exit('DATA/DATA.CVM não encontrado: esta ISO é mesmo o UN5 europeu (SLES-55605)?')
        lba, size = files['/DATA/DATA.CVM']
        f.seek(lba * SECTOR)
        data = f.read(size)
    return buscar(data, quero)


def buscar(data, quero):
    achados, pos = {}, data.find(b'\x1f\x8b\x08\x08')
    while pos >= 0 and len(achados) < len(quero):
        fim = data.find(b'\0', pos + 10, pos + 80)
        if fim > 0:
            nome = data[pos + 10:fim].decode('latin1').lower().rsplit('.', 1)[0]
            if nome in quero and nome not in achados:
                d = zlib.decompressobj(-15)
                achados[nome] = d.decompress(data[fim + 1:fim + 1 + 16 * 1024 * 1024])
        pos = data.find(b'\x1f\x8b\x08\x08', pos + 4)
    falta = set(quero) - set(achados)
    if falta:
        sys.exit('Não achei na ISO: ' + ', '.join(sorted(falta)))
    return achados


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    mods, iso = sys.argv[1], sys.argv[2]
    caminho = os.path.join(mods, 'laboratorio.txt')
    feito = os.path.join(mods, 'laboratorio.feito')
    if not os.path.exists(caminho):
        return
    texto = open(caminho, 'rb').read()
    marca = hashlib.sha1(texto).hexdigest()
    if os.path.exists(feito) and open(feito).read().strip() == marca:
        print('[laboratorio] receita sem mudanca: nada a montar')
        return
    receita = ler_receita(caminho)
    quero = set()
    for destino, anims in receita.items():
        quero.add(f'2{destino}bod1')
        quero.update(f'2{a[5:8]}bod1' for a in anims)
    print(f'[laboratorio] lendo da ISO: {", ".join(sorted(quero))}')
    arqs = arquivos_da_iso(iso, quero)
    for destino, anims in receita.items():
        dst = Ccs(arqs[f'2{destino}bod1'])
        secoes, arquivos, nomes = bytearray(), [], []
        for anim in anims:
            if any(n == anim.encode() for n, _ in dst.names):
                continue
            src = Ccs(arqs[f'2{anim[5:8]}bod1'])
            base = Ccs(montar(dst, secoes, arquivos, nomes)) if secoes else dst
            s, fl, nm = transplantar(base, src, anim)
            secoes += s
            arquivos += fl
            nomes += nm
        saida = os.path.join(mods, f'2{destino}bod1.ccs')
        data = montar(dst, secoes, arquivos, nomes)
        with open(saida, 'wb') as f:
            f.write(compactar(data, f'2{destino}bod1.tmp'))
        print(f'[laboratorio] {saida}: {len(anims)} golpe(s) extra(s), {len(data) - len(dst.d):+d} bytes')
    open(feito, 'w').write(marca + '\n')


if __name__ == '__main__':
    main()
