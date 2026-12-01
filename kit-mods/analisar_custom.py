#!/usr/bin/env python3
"""Mostra o que tem numa custom (mod do UN5 PAL) antes de portar: cada personagem novo dela, com
o tamanho do que vem junto, os avisos (o que pode dar errado), o corpo (altura e largura) e com
qual personagem do nosso UN5 ele mais se parece. A janela de habilidades usa isto na aba
"Portar da custom".

Uso:
  python kit-mods/analisar_custom.py "dump_iso_custom/UN6 A35.iso"
Grava kit-mods/extraido/analise-<nome da ISO>.json (a janela lê esse arquivo) e mostra uma tabela.
Leva alguns segundos por personagem; da segunda vez usa o que já tinha analisado (--de-novo refaz).
"""
import argparse, json, os, re, struct, subprocess, sys, zlib

KIT = os.path.dirname(os.path.abspath(__file__))
RAIZ = os.path.dirname(KIT)
ELF_PAL = os.path.join(RAIZ, 'motor-un5', 'dados-locais', 'SLES_556.05')
MODS = os.path.join(RAIZ, 'motor-un5', 'mods')
TEXT, HDR = 0x100000, 0x180

# nomes dos personagens do UN5 (só os certos; os outros aparecem pelo código)
NOMES_UN5 = {
    'nrt': 'Naruto', 'ssk': 'Sasuke', 'roc': 'Rock Lee', 'gar': 'Gaara', 'sik': 'Shikamaru', 'nej': 'Neji',
    'skr': 'Sakura', 'orc': 'Orochimaru', 'hak': 'Haku', 'zbz': 'Zabuza', 'hnt': 'Hinata', 'ten': 'Tenten',
    'tyo': 'Choji', 'ino': 'Ino', 'kib': 'Kiba', 'sin': 'Shino', 'knk': 'Kankuro', 'tmr': 'Temari',
    'guy': 'Guy', 'jry': 'Jiraiya', 'itc': 'Itachi', 'ksm': 'Kisame', 'tnd': 'Tsunade', 'szn': 'Shizune',
    'kbt': 'Kabuto', 'jrb': 'Jirobo', 'kdm': 'Kidomaru', 'tyy': 'Tayuya', 'skn': 'Sakon', 'kmm': 'Kimimaro',
    'asm': 'Asuma', 'krn': 'Kurenai', 'ank': 'Anko',
    'nrw': 'Naruto Shippuden', 'skw': 'Sakura Shippuden', 'gaw': 'Gaara Shippuden', 'knw': 'Kankuro Shippuden',
    'tmw': 'Temari Shippuden', 'chy': 'Chiyo', 'sco': 'Sasori', 'ddr': 'Deidara', 'new': 'Neji Shippuden',
    'tew': 'Tenten Shippuden', 'row': 'Rock Lee Shippuden', 'siw': 'Shikamaru Shippuden', 'guw': 'Guy Shippuden',
    'kkw': 'Kakashi Shippuden', 'itw': 'Itachi Shippuden', 'ksw': 'Kisame Shippuden', 'kiw': 'Kiba Shippuden',
    'snw': 'Shino Shippuden', 'hnw': 'Hinata Shippuden', 'tyw': 'Choji Shippuden', 'inw': 'Ino Shippuden',
    'jrw': 'Jiraiya Shippuden', 'tnw': 'Tsunade Shippuden', 'szw': 'Shizune Shippuden', 'asw': 'Asuma Shippuden',
    'orw': 'Orochimaru Shippuden', 'kbw': 'Kabuto Shippuden', 'ymt': 'Yamato', 'sai': 'Sai',
    'ssw': 'Sasuke Shippuden',
}
# palpites para os códigos de customs conhecidas (aparecem com "?")
PALPITES = {
    'irk': 'Iruka', 'kar': 'Karin', 'jug': 'Juugo', 'sgt': 'Suigetsu', 'tob': 'Tobi', 'hdn': 'Hidan',
    'kzu': 'Kakuzu', 'knn': 'Konan', 'pea': 'Pain', 'peb': 'Pain', 'pec': 'Pain', 'obt': 'Obito',
    'anb': 'ANBU', 'kkz': 'Kakashi', 'nwx': 'Naruto',
}
VAGAS = [9, 21, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 44, 45]


def roster_un5():
    """Personagens do UN5: número, código, nome, corpo, comandos e os nomes das animações (sem o código)."""
    d = open(ELF_PAL, 'rb').read()
    w = lambda a: struct.unpack_from('<I', d, a - TEXT + HDR)[0]
    f = lambda a: struct.unpack_from('<f', d, a - TEXT + HDR)[0]

    def cs(a):
        o = a - TEXT + HDR
        if not (0 <= o < len(d)):
            return ''
        return d[o:d.index(b'\0', o)].decode('latin1')
    out = []
    for cid in range(1, 96):
        b = w(0x5AC8C0 + 8 * cid + 4)
        if not (TEXT <= b < 0x700000) or w(0x418170 + 4 * cid) == 0:
            continue
        cod = cs(w(0x419550 + 4 * cid))
        an, n = w(b + 0x48), w(b + 0x44)
        suf = [cs(w(an + 4 * k))[8:] for k in range(n)] if TEXT <= an < 0x700000 and n < 400 else []
        out.append({'id': cid, 'codigo': cod, 'nome': NOMES_UN5.get(cod, cod),
                    'corpo': [round(f(b + 0x58), 1), round(f(b + 0x5C), 1), round(f(b + 0x60), 1)],
                    'comandos': w(b + 0x28), 'golpes': w(b + 0x38), 'sufixos': suf})
    return out


def nomes_cvm(iso):
    """Nomes dos arquivos do DATA.CVM da custom (os nomes de dentro dos gzip)."""
    sys.path.insert(0, KIT)
    from cvm import iso_files, SECTOR
    with open(iso, 'rb') as f:
        files = iso_files(f)
        lba, size = files['/DATA/DATA.CVM']
        f.seek(lba * SECTOR)
        data = f.read(size)
    nomes = set()
    for m in re.finditer(rb'\x1f\x8b\x08\x08', data):
        p = m.start() + 10
        e = data.find(b'\0', p, p + 40)
        if e > 0:
            nomes.add(data[p:e].decode('latin1', 'replace').lower())
    return nomes


def risco(a):
    if a['fora'] == 0 and a['jogo_diferente'] == 0 and a['btl'] <= 1 and a['funcoes'] <= 12:
        return 'baixo'
    if a['fora'] <= 2 and a['jogo_diferente'] <= 1 and a['btl'] <= 3:
        return 'medio'
    return 'alto'


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('iso', help='ISO da custom')
    ap.add_argument('--de-novo', action='store_true', help='analisa tudo de novo (sem usar o que já tinha)')
    A = ap.parse_args()
    extra = os.path.join(KIT, 'extraido')
    os.makedirs(extra, exist_ok=True)
    nome_iso = re.sub(r'[^A-Za-z0-9_.-]+', '_', os.path.splitext(os.path.basename(A.iso))[0])
    saida = os.path.join(extra, f'analise-{nome_iso}.json')
    antes = {}
    if os.path.exists(saida) and not A.de_novo:
        try:
            antes = {c['id']: c for c in json.load(open(saida, encoding='utf-8')).get('custom', [])}
        except ValueError:
            antes = {}
    tmp = os.path.join(extra, 'analise-tmp')
    base = [sys.executable, os.path.join(KIT, 'portar_custom.py'), A.iso, ELF_PAL, tmp]

    print('Lendo a lista de personagens da custom...', flush=True)
    r = subprocess.run(base + ['--id', '1', '--novo-id', '9', '--nome', 'X', '--listar'],
                       capture_output=True, text=True, encoding='utf-8', errors='replace')
    lista = [(int(m.group(1)), m.group(2)) for m in re.finditer(r'PERSONAGEM (\d+) (\w{3})', r.stdout)]
    if not lista:
        sys.exit('Não achei personagens novos nessa ISO (é uma custom do UN5 PAL?).\n' + r.stdout + r.stderr)
    un5 = roster_un5()
    print('Lendo os arquivos da custom...', flush=True)
    arquivos = nomes_cvm(A.iso)
    portados = {}
    if os.path.exists(os.path.join(MODS, 'personagens.txt')):
        for l in open(os.path.join(MODS, 'personagens.txt'), encoding='latin1'):
            p = l.split()
            if p and not l.startswith('#'):
                portados[p[0]] = next((x for x in p[2:] if x.isdigit()), '')

    custom = []
    for k, (cid, cod) in enumerate(lista):
        if cid in antes and antes[cid].get('codigo') == cod and 'sufixos' in antes[cid]:
            a = antes[cid]
        else:
            print(f'  [{k + 1}/{len(lista)}] {cid} {cod}...', flush=True)
            r = subprocess.run(base + ['--id', str(cid), '--novo-id', '9', '--nome', 'X', '--carga', '0x2100000', '--analisar'],
                               capture_output=True, text=True, encoding='utf-8', errors='replace')
            m = re.search(r'^JSON:(.*)$', r.stdout, re.M)
            if not m:
                erro = (r.stdout + r.stderr).strip().splitlines()[-1:] or ['?']
                custom.append({'id': cid, 'codigo': cod, 'erro': erro[0]})
                continue
            a = json.loads(m.group(1))
        # com quem se parece: as mesmas animações (sem o código) e o corpo
        meus = set(s for s in a['sufixos'] if s)
        parecidos = []
        for p in un5:
            deles = set(s for s in p['sufixos'] if s)
            if not deles or not meus:
                continue
            sim = len(meus & deles) / len(meus | deles)
            dc = ((p['corpo'][0] - a['corpo'][0]) ** 2 + (p['corpo'][1] - a['corpo'][1]) ** 2) ** 0.5
            parecidos.append((sim, -dc, p))
        parecidos.sort(key=lambda x: (x[0], x[1]), reverse=True)
        corpo = sorted(un5, key=lambda p: ((p['corpo'][0] - a['corpo'][0]) ** 2 + (p['corpo'][1] - a['corpo'][1]) ** 2))
        a['parecidos'] = [{'id': p['id'], 'codigo': p['codigo'], 'nome': p['nome'], 'animacoes_iguais': round(100 * s)}
                          for s, _, p in parecidos[:3]]
        a['corpo_parecido'] = [{'id': p['id'], 'codigo': p['codigo'], 'nome': p['nome'], 'corpo': p['corpo']} for p in corpo[:3]]
        a['nome'] = PALPITES.get(cod, cod) + ('?' if cod in PALPITES else '')
        a['risco'] = risco(a)
        a['arquivos'] = {'1bod1': f'1{cod}bod1.tmp' in arquivos, '2bod1': f'2{cod}bod1.tmp' in arquivos,
                         '3eye': f'3{cod}3eye.tmp' in arquivos, '3pct': f'3{cod}3pct.tmp' in arquivos}
        a['portado'] = portados.get(cod, '')
        custom.append(a)

    json.dump({'iso': os.path.abspath(A.iso), 'custom': custom,
               'un5': [{k: v for k, v in p.items() if k != 'sufixos'} for p in un5],
               'vagas': VAGAS}, open(saida, 'w', encoding='utf-8'), ensure_ascii=False, indent=1)

    print()
    print(f'{"num":>4} {"cod":4} {"nome":12} {"risco":6} {"func":>4} {"avisos":>6}  {"corpo":9} feito sobre (animações iguais)')
    for a in custom:
        if 'erro' in a:
            print(f'{a["id"]:>4} {a["codigo"]:4} ERRO: {a["erro"]}')
            continue
        av = a['fora'] + a['jogo_diferente'] + a['btl']
        par = a['parecidos'][0] if a['parecidos'] else None
        ps = f'{par["nome"]} ({par["id"]}, {par["animacoes_iguais"]}%)' if par else '-'
        extra_p = f'  [já portado na vaga {a["portado"]}]' if a['portado'] else ''
        print(f'{a["id"]:>4} {a["codigo"]:4} {a["nome"][:12]:12} {a["risco"]:6} {a["funcoes"]:>4} {av:>6}  '
              f'{int(a["corpo"][0])}x{int(a["corpo"][1]):<5} {ps}{extra_p}')
    print(f'\nGravado: {saida}')


if __name__ == '__main__':
    main()
