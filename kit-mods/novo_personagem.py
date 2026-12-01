#!/usr/bin/env python3
"""Porta um personagem de uma custom (mod do UN5 PAL) para o nosso UN5, do começo ao fim, sem
precisar mexer em nada à mão. É o que a ferramenta de habilidades chama no botão "Portar".

Faz, em ordem:
  1. kit-mods/portar_custom.py: ficha (.lutador), código próprio (janela de código), arquivos
     do personagem (1/2/3<código>...ccs), banco de som (<código>.som);
  2. retrato da luta (3<código>3pct.ccs): se a custom não tiver, o do modelo com o código trocado;
  3. <código>.patch: a vaga do personagem (nomes dos arquivos, código, materiais do rosto, som
     e lista do modelo), com os textos na memória extra do motor (0x2031000 + 0x100 * número);
  4. personagens.txt, jutsus.txt, itens.txt: a linha dele;
  5. codigo.txt: tira o número da lista de "personagens que não existem" do jogo;
  6. grade.patch: põe ele numa casa vazia da grade da seleção;
  7. kit-mods/selecao.py: o retrato da tela de seleção (mods/selecao.txt guarda todos).

Depois é rodar o construir.bat (o código próprio e o codigo.txt entram na montagem).

Uso:
  python kit-mods/novo_personagem.py --custom dump_iso_custom/CUSTOM.iso --id 121 --novo-id 9
         --codigo irk --nome "Iruka" [--modelo 70] [--pal dump_iso/UN5.iso]
"""
import argparse, glob, os, re, struct, subprocess, sys, unicodedata, zlib

KIT = os.path.dirname(os.path.abspath(__file__))
RAIZ = os.path.dirname(KIT)
MOTOR = os.path.join(RAIZ, 'motor-un5')
MODS = os.path.join(MOTOR, 'mods')
ELF_PAL = os.path.join(MOTOR, 'dados-locais', 'SLES_556.05')
TEXT, HDR = 0x100000, 0x180
# tabelas do executável do UN5 PAL (4 bytes por personagem, salvo dito)
T_CODIGO, T_2BOD, T_1BOD, T_3EYE, T_3PCT = 0x419550, 0x418170, 0x418790, 0x418DB0, 0x4193D0
T_MAT = 0x5B4E40        # 12 bytes: 3 ponteiros para registros de 16 bytes com o nome (MAT_<cód>eye1 ...)
T_SOM = 0x4156B0        # 12 bytes: posição no SNDDATA.BIN, cabeçalho, dados
T_LISTA = 0x417780
FALTANDO = 0x1FE500     # função com a lista fixa de personagens que não existem
GRADE = 0x2030000       # grade da seleção na memória extra (grade.patch), 8 bytes por coluna
TEXTOS = 0x2031000      # textos e materiais de cada personagem novo: + 0x100 * número
MODELOS = {70: 'kkw', 57: 'nrw'}


def log(s):
    print(s, flush=True)


def elf_word(elf, a):
    return struct.unpack_from('<I', elf, a - TEXT + HDR)[0]


def elf_str(elf, a):
    o = a - TEXT + HDR
    return elf[o:elf.index(b'\0', o)].decode('latin1')


def linhas_patch(a, data, comentario=None):
    """Linhas "lugar endereço bytes valor" (no início e a cada quadro) de 8 em 8 bytes."""
    out = [f'# {comentario}'] if comentario else []
    data = data + b'\0' * (-len(data) % 8)
    for k in range(0, len(data), 8):
        v = struct.unpack_from('<Q', data, k)[0]
        out += [f'0 {a + k:08x} 8 {v:016x}', f'1 {a + k:08x} 8 {v:016x}']
    return out


def palavra(a, v, comentario=None):
    out = [f'# {comentario}'] if comentario else []
    return out + [f'0 {a:08x} 4 {v:08x}', f'1 {a:08x} 4 {v:08x}']


def ler(nome):
    p = os.path.join(MODS, nome)
    return open(p, encoding='latin1').read().splitlines() if os.path.exists(p) else []


def ascii(t):
    return unicodedata.normalize('NFKD', t).encode('ascii', 'ignore').decode()


def gravar(nome, linhas):
    linhas = [ascii(l) for l in linhas]
    with open(os.path.join(MODS, nome), 'w', encoding='ascii', newline='\r\n') as f:
        f.write('\n'.join(linhas) + '\n')


def troca_linha(nome, codigo, nova, cabecalho):
    linhas = ler(nome) or [cabecalho]
    saida, achou = [], False
    for l in linhas:
        if l and not l.startswith('#') and l.split()[0] == codigo:
            if nova:
                saida.append(nova)
            achou = True
        else:
            saida.append(l)
    if not achou and nova:
        saida.append(nova)
    gravar(nome, saida)


def troca_selecao(novo, nova):
    linhas = ler('selecao.txt') or ['# Retratos da tela de selecao (kit-mods/novo_personagem.py e janela de habilidades):',
                                    '# numero|custom|ISO da custom|numero na custom   ou   numero|png|arquivo 168x168']
    saida = [l for l in linhas if l.startswith('#') or l.split('|')[0] != str(novo)]
    if nova:
        saida.append(nova)
    gravar('selecao.txt', saida)


def gz_com_nome(dados, nome):
    corpo = zlib.compress(dados, 9)[2:-4]
    return (b'\x1f\x8b\x08\x08\0\0\0\0\x00\x03' + nome.encode() + b'\0' + corpo +
            struct.pack('<II', zlib.crc32(dados) & 0xFFFFFFFF, len(dados) & 0xFFFFFFFF))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--custom', required=True, help='ISO da custom')
    ap.add_argument('--id', type=lambda x: int(x, 0), required=True, help='número do personagem na custom')
    ap.add_argument('--novo-id', type=lambda x: int(x, 0), required=True, help='vaga no nosso UN5 (9, 21, 23..33, 44, 45)')
    ap.add_argument('--codigo', required=True, help='código de 3 letras dos arquivos (ex.: irk)')
    ap.add_argument('--nome', required=True, help='nome para as anotações')
    ap.add_argument('--modelo', type=int, default=70,
                    help='personagem do UN5 em que ele se apoia (70 = Kakashi Shippuden, 57 = Naruto Shippuden; '
                         'o analisar_custom.py mostra o mais parecido)')
    ap.add_argument('--pal', help='ISO do seu UN5 PAL (padrão: a de dump_iso)')
    ap.add_argument('--sem-retrato-selecao', action='store_true')
    A = ap.parse_args()
    cod, novo = A.codigo.lower(), A.novo_id
    if not re.fullmatch(r'[a-z0-9]{3}', cod):
        sys.exit('O código precisa de 3 letras/números.')
    elf = open(ELF_PAL, 'rb').read()
    if not (1 <= A.modelo < 96) or elf_word(elf, T_2BOD + 4 * A.modelo) == 0:
        sys.exit(f'O {A.modelo} não é um personagem do UN5 (escolha um que exista no jogo).')
    mod_cod = elf_str(elf, elf_word(elf, T_CODIGO + 4 * A.modelo))
    pal_iso = A.pal or (glob.glob(os.path.join(RAIZ, 'dump_iso', '*.iso')) or [None])[0]
    if not pal_iso:
        sys.exit('Não achei a ISO do UN5 PAL em dump_iso (use --pal).')

    # a vaga precisa estar livre: sem código na tabela e sem outro personagem novo nela
    if elf_word(elf, T_2BOD + 4 * novo) != 0:
        sys.exit(f'O {novo} já é um personagem do jogo; escolha uma vaga vazia (9, 21, 23..33, 44, 45).')
    for l in ler('personagens.txt'):
        p = l.split()
        if not l or l.startswith('#') or len(p) < 2:
            continue
        if p[0] != cod and str(novo) in p[2:]:
            sys.exit(f'A vaga {novo} já é do {p[0]} (personagens.txt).')
        if p[0] == cod and str(novo) not in p[2:]:
            sys.exit(f'O código {cod} já foi portado em outra vaga (personagens.txt: "{l.strip()}").')

    # 1. ficha, código, arquivos e som
    # cada vaga tem 512 KB na memória extra do motor (ficha + código próprio), a partir de 0x2100000
    carga = 0x2100000 + 0x80000 * novo
    saida = os.path.join(MODS, 'portado-' + cod)
    janela = os.path.join(MODS, 'codigo-portado')
    cmd = [sys.executable, os.path.join(KIT, 'portar_custom.py'), A.custom, ELF_PAL, saida,
           '--id', str(A.id), '--novo-id', str(novo), '--nome', cod.upper(), '--codigo-nome', cod,
           '--carga', hex(carga), '--codigo', '0', '--janela', janela,
           '--modelo', str(A.modelo), '--chakra-do-modelo', '--animacoes-do-modelo', '--arremesso-do-modelo']
    log('> ' + ' '.join(cmd))
    r = subprocess.run(cmd)
    if r.returncode:
        sys.exit('portar_custom.py falhou (veja acima).')
    rel = open(os.path.join(saida, 'relatorio.log'), encoding='utf-8').read()
    m = re.search(r'animações "2(\w{3})bod1', rel)
    if m and m.group(1) != cod:
        import shutil
        shutil.rmtree(saida, ignore_errors=True)
        sys.exit(f'Na custom o código dos arquivos dele é "{m.group(1)}": use --codigo {m.group(1)}.')
    lut = os.path.join(saida, f'{cod}.lutador')
    if os.path.exists(lut):
        tam = struct.unpack_from('<I', open(lut, 'rb').read(), 12)[0]
        if tam > 0x80000:
            sys.exit(f'Ficha + código próprio dão {tam // 1024} KB: passa dos 512 KB da vaga.')
    for f in os.listdir(saida):
        if f.endswith(('.lutador', '.ccs', '.som')):
            os.replace(os.path.join(saida, f), os.path.join(MODS, f))
            log(f'  {f} -> mods')

    # 2. retrato da luta: o do modelo com o código trocado, se a custom não trouxe
    pct = os.path.join(MODS, f'3{cod}3pct.ccs')
    if not os.path.exists(pct):
        sys.path.insert(0, KIT)
        from selecao import gz_member
        dados = gz_member(pal_iso, f'3{mod_cod}3pct.tmp')
        dados = dados.replace(mod_cod.encode(), cod.encode())
        open(pct, 'wb').write(gz_com_nome(dados, f'3{cod}3pct.tmp'))
        log(f'  3{cod}3pct.ccs: o retrato da luta do {A.modelo} com o código {cod} (troque pelo dele quando tiver)')

    # 3. a vaga
    base = TEXTOS + 0x100 * novo
    L = [f'# {A.nome}: personagem {A.id} da custom, no nosso UN5 como {novo} (código {cod}), feito sobre o',
         f'# {A.modelo} ({mod_cod}). Gravado por kit-mods/novo_personagem.py. Formato: lugar(0 = no início,',
         '# 1 = a cada quadro) endereço bytes valor. Textos na memória extra do motor.']
    nomes = {0x00: f'2{cod}bod1.ccs', 0x10: f'1{cod}bod1.ccs', 0x20: f'3{cod}3eye.ccs', 0x30: f'3{cod}3pct.ccs', 0x40: cod}
    for o, s in nomes.items():
        L += linhas_patch(base + o, s.encode() + b'\0', s)
    L += palavra(T_CODIGO + 4 * novo, base + 0x40, 'código (tabela 0x419550)')
    L += palavra(T_2BOD + 4 * novo, base + 0x00, 'animações (2..bod1)')
    L += palavra(T_1BOD + 4 * novo, base + 0x10, 'modelo (1..bod1)')
    L += palavra(T_3EYE + 4 * novo, base + 0x20, 'olhos (3..3eye)')
    L += palavra(T_3PCT + 4 * novo, base + 0x30, 'retrato da luta (3..3pct)')
    for k in range(3):
        nome = elf_str(elf, elf_word(elf, T_MAT + 12 * A.modelo + 4 * k)).replace(mod_cod, cod)
        L += linhas_patch(base + 0x50 + 0x10 * k, nome.encode() + b'\0', nome)
        L += palavra(T_MAT + 12 * novo + 4 * k, base + 0x50 + 0x10 * k)
    L.append('# som: o do modelo no início (o motor usa o <código>.som da pasta, se tiver)')
    for k in range(3):
        L.append(f'0 {T_SOM + 12 * novo + 4 * k:08x} 4 {elf_word(elf, T_SOM + 12 * A.modelo + 4 * k):08x}')
    L += palavra(T_LISTA + 4 * novo, elf_word(elf, T_LISTA + 4 * A.modelo), 'lista por personagem (a do modelo)')
    gravar(f'{cod}.patch', L)
    log(f'  {cod}.patch: a vaga {novo}')

    # 4. personagens.txt, jutsus.txt, itens.txt
    # personagens.txt: a linha dele, com o nome logo antes (a janela de habilidades mostra esse nome)
    pl = ler('personagens.txt') or ['# personagens novos: codigo dos arquivos, personagem do UN5 em que ele e feito, numero, opcoes']
    saida_p = []
    for l in pl:
        if (l and not l.startswith('#') and l.split()[0] == cod) or l == f'# nome: {ascii(A.nome)} ({cod})':
            continue
        saida_p.append(l)
    saida_p += [f'# nome: {A.nome} ({cod})', f'{cod} {mod_cod} {novo} sem-cena']
    gravar('personagens.txt', saida_p)
    jut = [l for l in ler('jutsus.txt') if l and not l.startswith('#') and l.split()[0] == cod]
    if not jut:
        troca_linha('jutsus.txt', cod, f'{cod} {2 * A.modelo} {2 * A.modelo + 1}',
                    '# Jutsus de um personagem novo: codigo, jutsu 1 (cima + bolinha), jutsu 2 (baixo + bolinha).')
    log('  personagens.txt e jutsus.txt (jutsus do modelo; troque na janela de habilidades)')

    # 5. lista de personagens que não existem: troca "addiu v0, zero, número" por 0x7FFF
    ct = ler('codigo.txt')
    for a in range(FALTANDO, FALTANDO + 0x100, 4):
        w = elf_word(elf, a)
        if w == 0x24020000 | novo:
            linha = f'{a:08x} {w:08x} {0x24027FFF:08x}'
            if not any(l.startswith(f'{a:08x}') for l in ct):
                ct += [f'# o {novo} ({A.nome}, codigo {cod}) sai da lista de personagens que nao existem', linha]
                gravar('codigo.txt', ct)
                log(f'  codigo.txt: o {novo} sai da lista de personagens que não existem')
            break

    # 6. grade: primeira casa vazia
    gl = ler('grade.patch')
    colunas = {}
    for l in gl:
        p = l.split('#')[0].split()
        if len(p) == 4 and p[0] == '0' and p[2] == '8':
            colunas[int(p[1], 16)] = int(p[3], 16)
    ja = any((v & 0xFFFFFFFF) == novo or (v >> 32) == novo for v in colunas.values())
    if not ja:
        livre = None
        for a in sorted(colunas):
            v = colunas[a]
            if (v & 0xFFFFFFFF) == 0:
                livre, novo_v = a, (v & ~0xFFFFFFFF) | novo
                break
            if (v >> 32) == 0:
                livre, novo_v = a, (v & 0xFFFFFFFF) | (novo << 32)
                break
        if livre is None:
            log('  AVISO: a grade não tem casa vazia; ponha ele à mão em mods/grade.patch')
        else:
            saida_g = []
            for l in gl:
                p = l.split('#')[0].split()
                if len(p) == 4 and p[2] == '8' and int(p[1], 16) == livre:
                    l = f'{p[0]} {p[1]} 8 {novo_v:016x}  # {A.nome} ({novo})'
                saida_g.append(l)
            gravar('grade.patch', saida_g)
            log(f'  grade.patch: casa na coluna {(livre - GRADE) // 8 + 1}')

    # 7. retrato da seleção (todos os personagens de mods/selecao.txt)
    if not A.sem_retrato_selecao:
        troca_selecao(novo, f'{novo}|custom|{os.path.abspath(A.custom)}|{A.id}')
        refaz_selecao(pal_iso)
    log(f'Pronto: {A.nome} na vaga {novo}. Rode o construir.bat (codigo proprio e codigo.txt).')


def refaz_selecao(pal_iso):
    """Refaz charsel1.ccs e selecao.patch com todos os retratos de mods/selecao.txt
    (linhas "número|custom|ISO|número_na_custom" ou "número|png|ARQUIVO")."""
    customs, pngs = {}, []
    for l in ler('selecao.txt'):
        if not l or l.startswith('#'):
            continue
        p = l.split('|')
        if len(p) == 4 and p[1] == 'custom':
            customs.setdefault(p[2], []).append(f'{p[3]}:{p[0]}')
        elif len(p) == 3 and p[1] == 'png':
            pngs.append(f'{p[2]}:{p[0]}')
    if not customs and not pngs:
        return
    cmd = [sys.executable, os.path.join(KIT, 'selecao.py'), pal_iso, MODS]
    if len(customs) > 1:
        log('  AVISO: retratos de mais de uma custom: por enquanto só a primeira entra')
    for iso, pares in list(customs.items())[:1]:
        cmd += ['--custom', iso] + pares
    if pngs:
        cmd += ['--png'] + pngs
    log('> ' + ' '.join(cmd))
    subprocess.run(cmd)


if __name__ == '__main__':
    if len(sys.argv) > 1 and sys.argv[1] == '--so-selecao':
        # só refaz os retratos da seleção (a janela de habilidades chama assim ao trocar um retrato)
        refaz_selecao(sys.argv[2] if len(sys.argv) > 2 else (glob.glob(os.path.join(RAIZ, 'dump_iso', '*.iso')) or [None])[0])
    else:
        main()
