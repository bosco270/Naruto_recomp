#!/usr/bin/env python3
"""Laboratório de golpes: monta os arquivos de animação dos personagens com golpes de outros.

A receita fica em motor-un5/mods/laboratorio.txt, uma linha por personagem que recebe:

    kkw: ANM_pnrwkcn10 ANM_pnrwkca40
    # comentário

(o código de 3 letras de quem recebe, dois-pontos, e os nomes das animações; o dono de cada
animação sai do próprio nome: ANM_pNRWxxxx = Naruto Shippuden). Na luta, o painel (F1) mostra
essas animações na coluna "Animação" de cada golpe.

Animação editada (estúdio de golpes, F1): troca o conteúdo de uma animação do personagem por
pedaços de outras, cortados quadro a quadro, sem mudar o nome (o golpe continua achando ela):

    kkw: ANM_pkkwpnc10=ANM_pkkwpnc10[0-5]+ANM_pnrwkck10[3-13]

(os quadros 0 a 5 do próprio soco e depois os quadros 3 a 13 de um chute do Naruto). Os pedaços
vêm sempre do arquivo original, então editar de novo não acumula.

Roda sozinho no começo do gravar-sessao.bat e só refaz os arquivos quando a receita muda
(mods/laboratorio.feito guarda a receita da última montagem). Na mão:
  python kit-mods/laboratorio.py motor-un5/mods "dump_iso/SUA.iso"

Lê os arquivos da SUA ISO; nada do jogo fica neste script.
"""
import hashlib, os, re, struct, sys, zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from animacao import Ccs, transplantar, montar, compactar, situacao  # noqa: E402
from cvm import iso_files, SECTOR  # noqa: E402
import anim_quadros as quadros  # noqa: E402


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
            if '=' in a:
                ler_edicao(a, n)
            elif not re.match(r'^ANM_p[0-9a-z]{3}\w+$', a):
                sys.exit(f'laboratorio.txt linha {n}: "{a}" não parece um nome de animação (ANM_pXXX...)')
        receita.setdefault(m.group(1).lower(), []).extend(anims)
    return receita


def ler_edicao(item, n=0):
    """'ANM_alvo=ANM_a[0-5]+ANM_b[3-13]' -> (alvo, [(anim, primeiro, ultimo), ...])"""
    alvo, _, resto = item.partition('=')
    if not re.match(r'^ANM_\w+$', alvo):
        sys.exit(f'laboratorio.txt linha {n}: "{alvo}" não parece um nome de animação')
    partes = []
    for pedaco in resto.split('+'):
        m = re.fullmatch(r'(ANM_p[0-9a-z]{3}\w*)\[(\d+)-(\d+)\]', pedaco)
        if not m or int(m.group(2)) > int(m.group(3)):
            sys.exit(f'laboratorio.txt linha {n}: "{pedaco}" deveria ser como ANM_pkkwpnc10[0-5]')
        partes.append((m.group(1), int(m.group(2)), int(m.group(3))))
    return alvo, partes


def arquivos_da_receita(destino, itens):
    """Arquivos de personagem que a linha usa (o do próprio e os de onde vêm as animações)."""
    quero = {f'2{destino}bod1'}
    for item in itens:
        if '=' in item:
            quero.update(f'2{a[5:8]}bod1' for a, _, _ in ler_edicao(item)[1])
        else:
            quero.add(f'2{item[5:8]}bod1')
    return quero


def secao_anim(ccs, anim):
    """(posição, corpo) da seção de quadros (0xCCCC0700) da animação no arquivo."""
    alvo = {i for i, (n, _) in enumerate(ccs.names) if n == anim.encode()}
    achou = None
    for k, off, b in ccs.secs:
        if k == 0xCCCC0700 and struct.unpack_from('<I', b, 0)[0] in alvo:
            achou = (off, b)
    if achou is None:
        raise SystemExit(f'{anim} não tem animação neste arquivo')
    return achou


def editar(data, destino, item, arqs):
    """Troca os quadros da animação alvo pelos pedaços pedidos (lidos dos arquivos originais)."""
    alvo_nome, partes = ler_edicao(item)
    dst = Ccs(data)
    off, corpo = secao_anim(dst, alvo_nome)
    alvo = quadros.ler(corpo)
    pedacos = []
    for anim, i0, i1 in partes:
        src = Ccs(arqs[f'2{anim[5:8]}bod1'])
        _, b = secao_anim(src, anim)
        pedacos.append((quadros.ler(b), lambda i, s=src: s.nome(i)[0], i0, i1))
    novo = quadros.escrever(quadros.compor(alvo, lambda i: dst.nome(i)[0], pedacos))
    secao = struct.pack('<II', 0xCCCC0700, len(novo) // 4) + novo
    total = struct.unpack_from('<I', novo, 4)[0]
    print(f'[laboratorio] {destino}: {alvo_nome} editada ({total} quadros)')
    return bytes(data[:off]) + secao + bytes(data[off + 8 + len(corpo):])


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
    """quero = nomes pedidos, ou None para todos os 2???bod1 (menos o esqueleto comum)."""
    todos = quero is None
    achados, pos = {}, data.find(b'\x1f\x8b\x08\x08')
    while pos >= 0 and (todos or len(achados) < len(quero)):
        fim = data.find(b'\0', pos + 10, pos + 80)
        if fim > 0:
            nome = data[pos + 10:fim].decode('latin1').lower().rsplit('.', 1)[0]
            pedido = re.fullmatch(r'2[0-9a-z]{3}bod1', nome) and nome != '2cmnbod1' if todos else nome in quero
            if pedido and nome not in achados:
                d = zlib.decompressobj(-15)
                achados[nome] = d.decompress(data[fim + 1:fim + 1 + 16 * 1024 * 1024])
        pos = data.find(b'\x1f\x8b\x08\x08', pos + 4)
    falta = set() if todos else set(quero) - set(achados)
    if falta:
        sys.exit('Não achei na ISO: ' + ', '.join(sorted(falta)))
    return achados


def portados(mods):
    """Códigos dos personagens portados (mods/personagens.txt): os arquivos deles não estão na ISO."""
    caminho = os.path.join(mods, 'personagens.txt')
    if not os.path.exists(caminho):
        return set()
    cods = set()
    for linha in open(caminho, encoding='utf-8', errors='replace'):
        partes = linha.split('#', 1)[0].split()
        if partes:
            cods.add(partes[0].lower())
    return cods


def base_portada(mods, nome, cods):
    """Arquivo intacto de um personagem portado, ou None para quem vem da ISO. Na primeira vez guarda
    uma cópia do arquivo dele em mods/guardado/laboratorio, para nunca montar em cima de uma montagem."""
    if nome[1:4] not in cods:
        return None
    guardado = os.path.join(mods, 'guardado', 'laboratorio', nome + '.ccs')
    if not os.path.exists(guardado):
        atual = os.path.join(mods, nome + '.ccs')
        if not os.path.exists(atual):
            sys.exit(f'[laboratorio] não achei {atual} (personagem portado)')
        os.makedirs(os.path.dirname(guardado), exist_ok=True)
        with open(atual, 'rb') as f, open(guardado, 'wb') as g:
            g.write(f.read())
    d = open(guardado, 'rb').read()
    return zlib.decompressobj(31).decompress(d) if d[:2] == b'\x1f\x8b' else d


def catalogar(mods, iso):
    """mods/laboratorio-catalogo.txt: de cada personagem, as animações que não chegam inteiras em
    outro (clone, objeto) ou que não dá para levar. O painel (F1) usa para avisar antes da troca.
    Feito uma vez só (lê o DATA.CVM inteiro); apague o arquivo para refazer."""
    saida = os.path.join(mods, 'laboratorio-catalogo.txt')
    versao = '# versao 2'
    if os.path.exists(saida) and open(saida, encoding='utf-8', errors='replace').readline().strip() == versao:
        return
    print('[laboratorio] primeira vez: vendo quais golpes de cada personagem dá para levar (só desta vez)...')
    arqs = arquivos_da_iso(iso, None)
    cods = portados(mods)
    for c in sorted(cods):
        try:
            base = base_portada(mods, f'2{c}bod1', cods)
        except SystemExit:
            continue
        if base is not None:
            arqs[f'2{c}bod1'] = base
    linhas = [versao, '# Feito pelo laboratorio.py: animações que não chegam inteiras em outro personagem.',
              '# ok = só o corpo (não aparece aqui); clone/objeto = essa parte não aparece; nao = não dá para levar.']
    for nome in sorted(arqs):
        cod = nome[1:4]
        try:
            ccs = Ccs(arqs[nome])
        except SystemExit:
            continue
        ruins = []
        for n, _ in ccs.names:
            if n.startswith(b'ANM_'):
                r = situacao(ccs, n.decode('latin1'), cod)
                if r != 'ok':
                    ruins.append(f'{n.decode("latin1")}={r}')
        linhas.append(f'{cod}: ' + ' '.join(ruins))
    with open(saida, 'w', encoding='utf-8') as f:
        f.write('\n'.join(linhas) + '\n')
    print(f'[laboratorio] {saida}: {len(arqs)} personagens')


def montar_um(mods, destino, itens, arqs, avisos):
    dst = Ccs(arqs[f'2{destino}bod1'])
    secoes, arquivos, nomes = bytearray(), [], []
    anims = [a for a in itens if '=' not in a]
    edicoes = [a for a in itens if '=' in a]
    for anim in anims:
        if any(n == anim.encode() for n, _ in dst.names):
            continue
        src = Ccs(arqs[f'2{anim[5:8]}bod1'])
        base = Ccs(montar(dst, secoes, arquivos, nomes)) if secoes else dst
        try:
            s, fl, nm = transplantar(base, src, anim)
        except SystemExit as e:  # uma animação que não dá para levar não derruba as outras
            motivo = ('usa um objeto a mais (clone, arma ou efeito): ainda não dá para levar'
                      if 'Seção inesperada' in str(e) else str(e))
            print(f'[laboratorio] AVISO: {anim} ficou de fora: {motivo}')
            avisos.append(f'{destino}: {anim[4:]} {motivo}')
            continue
        secoes += s
        arquivos += fl
        nomes += nm
    saida = os.path.join(mods, f'2{destino}bod1.ccs')
    data = montar(dst, secoes, arquivos, nomes) if secoes else bytes(dst.d)
    for item in edicoes:  # uma edição com problema não derruba as outras
        try:
            data = editar(data, destino, item, arqs)
        except (SystemExit, Exception) as e:
            print(f'[laboratorio] AVISO: {item.partition("=")[0]} não foi editada: {e}')
            avisos.append(f'{destino}: {item.partition("=")[0][4:]} não foi editada ({e})')
    with open(saida, 'wb') as f:
        f.write(compactar(data, f'2{destino}bod1.tmp'))
    print(f'[laboratorio] {saida}: {len(anims)} golpe(s) extra(s), {len(edicoes)} animação(ões) editada(s), {len(data) - len(dst.d):+d} bytes')


def ler_feito(feito):
    """{destino: marca da linha dele} da última montagem (versão antiga: só a marca geral)."""
    feitos = {}
    if os.path.exists(feito):
        for linha in open(feito, encoding='utf-8', errors='replace'):
            partes = linha.split()
            if len(partes) == 2 and len(partes[0]) == 3:
                feitos[partes[0]] = partes[1]
    return feitos


def voltar_ao_original(mods, destino, cods):
    """O personagem saiu da receita: o arquivo dele volta a ser o original."""
    saida = os.path.join(mods, f'2{destino}bod1.ccs')
    guardado = os.path.join(mods, 'guardado', 'laboratorio', f'2{destino}bod1.ccs')
    if destino in cods and os.path.exists(guardado):
        with open(guardado, 'rb') as f, open(saida, 'wb') as g:
            g.write(f.read())
        print(f'[laboratorio] {destino}: voltou ao arquivo original (portado)')
    elif os.path.exists(saida):
        os.replace(saida, saida + '.off')
        print(f'[laboratorio] {destino}: voltou ao arquivo da ISO ({os.path.basename(saida)} virou .off)')


def da_iso(mods, iso, quero):
    """Arquivos da ISO, com cópia em mods/guardado/laboratorio/iso (a ISO só é lida uma vez por arquivo)."""
    pasta = os.path.join(mods, 'guardado', 'laboratorio', 'iso')
    arqs, falta = {}, set()
    for nome in quero:
        c = os.path.join(pasta, nome + '.ccs')
        if os.path.exists(c):
            arqs[nome] = open(c, 'rb').read()
        else:
            falta.add(nome)
    if falta:
        print(f'[laboratorio] lendo da ISO: {", ".join(sorted(falta))}')
        novos = arquivos_da_iso(iso, falta)
        os.makedirs(pasta, exist_ok=True)
        for nome, d in novos.items():
            with open(os.path.join(pasta, nome + '.ccs'), 'wb') as f:
                f.write(d)
        arqs.update(novos)
    return arqs


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    mods, iso = sys.argv[1], sys.argv[2]
    caminho = os.path.join(mods, 'laboratorio.txt')
    feito = os.path.join(mods, 'laboratorio.feito')
    catalogar(mods, iso)
    receita = ler_receita(caminho) if os.path.exists(caminho) else {}
    marcas = {d: hashlib.sha1(' '.join(a).encode()).hexdigest()[:16] for d, a in receita.items() if a}
    antes = ler_feito(feito)
    cods = portados(mods)
    for destino in sorted(set(antes) - set(marcas)):
        voltar_ao_original(mods, destino, cods)
    mudou = {d: receita[d] for d in marcas if antes.get(d) != marcas[d]}
    if not mudou:
        print('[laboratorio] receita sem mudanca: nada a montar')
    else:
        quero = set()
        for destino, itens in mudou.items():
            quero.update(arquivos_da_receita(destino, itens))
        # personagens portados (Iruka, Tobi...) não estão na ISO: a base é o arquivo deles na pasta mods,
        # guardado intacto em mods/guardado/laboratorio na primeira vez (para não montar em cima de uma montagem)
        arqs = {}
        for nome in sorted(quero):
            intacto = base_portada(mods, nome, cods)
            if intacto is not None:
                arqs[nome] = intacto
        arqs.update(da_iso(mods, iso, quero - set(arqs)))
        avisos = []
        for destino, anims in mudou.items():
            try:
                montar_um(mods, destino, anims, arqs, avisos)
            except (SystemExit, Exception) as e:  # um personagem com problema não impede os outros
                print(f'[laboratorio] AVISO: {destino} não foi montado: {e}')
                avisos.append(f'{destino}: o arquivo não foi montado ({e})')
                marcas.pop(destino, None)
        # o painel (F1) mostra estes avisos na seção do Laboratório (os de quem não mudou continuam)
        caminho_av = os.path.join(mods, 'laboratorio-avisos.txt')
        velhos = []
        if os.path.exists(caminho_av):
            velhos = [l for l in open(caminho_av, encoding='utf-8', errors='replace').read().splitlines()
                      if l[:3] in marcas and l[:3] not in mudou]
        with open(caminho_av, 'w', encoding='utf-8') as f:
            f.write(''.join(a + '\n' for a in velhos + avisos))
    with open(feito, 'w', encoding='utf-8') as f:
        f.write(''.join(f'{d} {m}\n' for d, m in sorted(marcas.items())))


if __name__ == '__main__':
    main()
