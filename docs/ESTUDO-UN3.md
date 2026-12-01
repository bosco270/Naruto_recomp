# Estudo: Ultimate Ninja 3 × Ultimate Ninja 5

Comparação feita em 22/11 com as cópias do próprio usuário (UN3 PAL SLES-55237 e UN5 PAL
SLES-55605). Nenhum dado dos jogos está no repositório: só o que foi observado. As ISOs ficam
em `dump_un3\` e `dump_iso\`, fora do Git. Os arquivos acima de 400 MB são divididos com
`kit-mods\dividir-cvm-un3.bat` / `dividir-cvm-un5.bat` para a análise.

## O que é igual

- **Disco:** mesma organização (`DATA\*.CVM`, `PRG\*.BIN`, AFS de áudio). O UN3 tem um CVM por
  idioma (`DATAE/F/G/I/S.CVM`, 516 MB cada); o UN5 tem um `DATA.CVM` só (725 MB).
- **Pacote de dados:** o mesmo contêiner CVM com arquivos gzip nomeados; `kit-mods/cvm.py` funciona
  nos dois. UN3: 2.399 arquivos (1,5 GB). UN5: 3.551 (2,3 GB).
- **Formato CCS:** mesma versão (291) nos dois jogos.
- **Código de batalha:** os dois são módulos `MWo3` (UN3 `PRG\BATTLE.BIN`, UN5 `PRG\BTL.BIN`).
- **Nomes:** os mesmos códigos de 3 letras por personagem e o mesmo padrão de arquivos
  (`1xxxbod1` modelo, `2xxxbod1` animações de batalha, `2xxxcha0/1` especiais, `3xxx3pct` retrato).
- **Esqueleto comum** (`2cmn`): 44 ossos iguais. O UN3 tem 5 ossos a mais (cachecol, "muffler").
- **Animações:** nomeadas por golpe (`ANM_p<código><golpe><n>`). Nos 43 personagens que têm
  arquivos de batalha nos dois jogos, os conjuntos são quase idênticos: o UN5 herdou os golpes do UN3.
  As diferenças são de 0 a 6 animações por personagem, quase todas de efeito (`e0x_*`).

## O que muda

- **Personagens jogáveis no UN3 sem arquivos de batalha no UN5:** Kakashi clássico (`kks`), Guy
  (`guy`), Itachi (`itc`), Kisame (`ksm`), Orochimaru (`orc`), Tsunade (`tnd`), Asuma (`asm`),
  Jiraiya (`jry`), Kurenai (`krn`), Kabuto (`kbt`), Sakon (`szn`) e mais dois (`anb`, `nrz`). No UN5
  eles só têm retrato, ícone ou modelo de menu.
- **Mas o UN5 ainda conhece esses personagens:** o executável do UN5 tem uma tabela com 91 códigos
  de personagem que inclui todos eles. E o código de batalha do UN5 ainda cita os arquivos de especial
  do Kakashi clássico (`2kkscha0/1`) e as animações do ultimate dele (`pkkscha11–15`).

## Consequência para o kit de personagens

Portar um golpe isolado de um personagem que existe nos dois jogos não faz sentido: ele já está no
UN5. O piloto natural é **trazer um personagem clássico inteiro do UN3**, começando pelo Kakashi
clássico: mesmo formato, mesmo esqueleto, e o UN5 ainda tem o código e o lugar na tabela dele.

## Piloto: Kakashi clássico (`kks`) — como o UN5 escolhe os personagens

Levantado no executável do UN5 (22/11):

- **Tabela de códigos:** 91 códigos de 3 letras; o Kakashi clássico é o índice 7. Os personagens
  são identificados por esse índice.
- **Tabelas de arquivos por personagem:** o executável tem listas com o nome do arquivo de cada
  personagem (`2xxxbod1.ccs` animações de batalha, `1xxxbod1.ccs` modelo, `3xxx3pct/3eye.ccs`
  retrato, `2xxxcha0/1.ccs` especiais). Os clássicos que faltam no disco (`kks`, `guy`, `itc`, …) não
  estão nas listas de `bod1`; algumas listas de `cha0/1` ainda citam clássicos (`orc`, `jry`, `tnd`,
  `asm`, `krn`, `kbt`, `szn`).
- **Leitura dos arquivos:** pela biblioteca de arquivos da CRI (`cvFsOpen` e afins, volume ROFS sobre
  `DATA.CVM`), sempre pelo nome. É o ponto natural para a camada de mods (2.2): quando existir
  `mods\<nome>.ccs`, o motor entrega esse arquivo no lugar do que está no disco, sem tocar na ISO.

Plano do piloto:

1. **Camada de mods (2.2):** interceptar a abertura de arquivos por nome e servir `mods\`. Primeiro
   teste: trocar um arquivo existente (um retrato) e ver a mudança no jogo.
2. **Arquivos do Kakashi clássico:** extraídos do disco UN3 do próprio usuário para `mods\` (nunca
   para o Git).
3. **Vaga no elenco:** acrescentar `kks` às listas de arquivos e à grade da seleção de personagens
   (a tabela da grade ainda precisa ser localizada; o caminho mais curto é observar o jogo rodando).
4. **Golpes:** testar o que o código de batalha do UN5 já tem para ele; o que faltar vem do UN3.

### Diretórios do `DATA.CVM` na memória (memória gravada na seleção de personagens, 22/11)

- As funções `ROFS_*` do executável chamam a implementação por uma tabela de funções que o jogo
  preenche ao ligar.
- Cada pasta do CVM, quando carregada, vira uma tabela na memória: entradas de **48 bytes** =
  tamanho do arquivo (u32, tamanho do gzip), 0 (u32), setor (u32, relativo ao volume; no disco o
  arquivo começa 3 setores depois), 2 bytes de atributos (`02` = pasta) e o nome em maiúsculas
  (34 bytes). As duas primeiras são `.` e `..`.
- Antes da tabela há um cabeçalho com o nome da pasta, a quantidade de entradas e o espaço
  reservado. Pastas vistas: `player` (149 entradas, espaço para 152; especiais `2xxxCHA0/1`, dados
  `XXX_BTL`…) e `model` (77 entradas, espaço para 80; os `2xxxBOD1`). As entradas não estão em
  ordem alfabética: a busca é linear.
- Consequência: cada pasta tem 3 vagas livres. Dá para **acrescentar** arquivos novos (como os do
  Kakashi clássico) sem mover nada: escrever a entrada numa vaga, aumentar a contagem e apontar o
  setor para uma área que o motor serve a partir de `mods\`.

### Andamento (22/11, noite)

- **Pasta de mods funcionando** (`runtime/src/mods.cpp`, `PS2_MODS`, ligada pelo `gravar-sessao.bat`
  quando `motor-un5\mods` existe). Cada arquivo da pasta é um arquivo do jogo, gzip como no disco.
  `personagens.txt` (`kks kkw`) diz que os arquivos de `kks` vão para as pastas onde está o
  arquivo equivalente de `kkw`. Os setores são servidos de uma cena do Master Mode
  (`PPT2260_ST00.CCS`, 2,3 MB). Provado no jogo: um retrato trocado foi lido e desenhado.
- O retrato `3KKS3PCT` que ainda existe no UN5 está incompleto (só paleta, sem imagem): no jogo
  ele aparece como o Naruto, a imagem reserva.
- Os 4 arquivos do Kakashi clássico (modelo `1KKSBOD1`, animações `2KKSBOD1`, especiais
  `2KKSCHA0/1`) entram nas pastas `pl` e `model` a cada sessão.
- **Vaga na seleção:** ainda não localizada. O jogo tem uma lista de 74 personagens jogáveis
  (nomes `2xxxbod1.ccs` em ordem de vaga) que não inclui `kks` nem `orc`; a grade usa essa
  numeração. Comparar duas memórias (cursor no Kakashi × no Naruto) não isolou o cursor: as
  sessões diferem em milhões de bytes.
- **Vigia de memória** (`runtime/src/watch.cpp`, `PS2_WATCH=endereço:tamanho,...`,
  `gravar-sessao-vigia.bat`): as páginas vigiadas ficam inacessíveis; cada acesso é anotado com
  o `pc`/`ra` do jogo e a instrução roda de novo com a página aberta. Desligada, não custa nada.

### Marco (23/11, madrugada): o modelo do Kakashi clássico do UN3 anda dentro do UN5

O personagem 8 (`kks`) entrou na luta com o corpo e as animações do UN3. O caminho, na ordem em
que cada trava apareceu:

1. **Grade da seleção:** 31 colunas × 2 linhas, lista de números em `0x5DD610`. O 8 ocupa a casa
   do Zabuza (`0x5DD704`) para teste.
2. **"?" na casa:** o código tem uma lista fixa de personagens que "não existem" (função
   `0x1FE500`). O 8 sai dela com um ajuste de código aplicado na tradução (`mods\codigo.txt`,
   opção nova `--code-patches` do `eerecomp`, que confere o valor original antes de trocar).
   O save guarda um byte por personagem em `*(*(gp-0x1F0)+4) + 0x908 + número`; a camada de mods
   liga o do 8 na memória.
3. **Busca de arquivo:** pastas marcadas como ordenadas usam **busca binária** por nome
   (`0x1225A0`); a entrada nova é inserida na posição alfabética (corrige a nota anterior de que
   a busca era linear).
4. **Tamanho descompactado:** o `gzlist.txt` vira, na partida, uma árvore de pastas em
   `0x631560` (nó de arquivo: próximo, nome, tamanho em `+0x24`). Arquivo fora dela nunca termina
   de carregar. Os novos ganham um nó emprestado de `adv/event` (textos do Master Mode).
5. **Som:** tabela por personagem em `0x4156B0` (12 bytes: posição no `SOUND.AFS`, cabeçalho,
   dados). A do 8 era `FFFFFFFF` e mandava lixo ao processador de som. Usa a do Kakashi
   Shippuden (70).
6. **Lutador:** tabela em `0x5AC8C0` (8 bytes por personagem: função que cria o lutador, dados).
   O 8 usava a do Naruto; agora a do Kakashi Shippuden. Lista por personagem em `0x417780`
   também copiada da do 70.
7. **Nomes internos:** a lógica do Kakashi Shippuden procura `pl/2kkwbod1.ccs` e nomes `kkw`.
   O arquivo de animações do UN5 nasceu do clássico: trocando `kks`→`kkw` na tabela de nomes
   (entrada por entrada, inclusive ossos com espaço, como `OBJ_1kks00t0 pelvis`), o clássico tem
   108 das 114 animações e 85 dos 89 ossos que o UN5 usa.

Ferramentas novas desta etapa: sondas (`mods\sondas.txt` → `--probes`, mostram nomes de arquivo
nos registros), registro de leituras (`gravar-sessao-leituras.bat`, `PS2_MODS_LOG=1`) e
`resumir-registro.bat` para registros grandes.

### Marco (23/11, 2h): Kakashi clássico com entidade própria, ao lado do Kakashi Shippuden

- O bloco de dados do lutador (`0x5325C0` para o 70, 0xE0 bytes) começa com o número do
  personagem e tem o nome do arquivo de animações em `+8`. Nomes como `OBJ_1%s00t0 body`,
  `CLT_1%sbody` e o `2xxxbod1` procurado na luta saem do código desse número.
- O construtor do Kakashi Shippuden (`0x2D0350`) não usa a tabela `0x5AC8C0`: lê o registro fixo
  `0x5326A0`, que aponta para o bloco, e copia o começo do bloco para o lutador.
- Entidade do clássico (`mods.cpp`, `entities()` e `on_probe()`): cópia do bloco nos bytes da
  função `0x1FE500` (que roda traduzida), com número 8 e `2kksbod1.ccs`; na tabela, o 8 recebe
  o construtor do 70 e a cópia. Uma sonda na entrada do construtor (no `mods\sondas.txt`) vê o
  personagem em `s1` (o módulo de batalha chama a criação em `0x71E7AC` com ele ali) e aponta o
  registro para a cópia só enquanto monta o 8.
- Arquivos do clássico: nomes originais `kks` do UN3, exceto os 126 que o programa tem escritos
  fixos (animações `ANM_pkkw…`/`ANM_ekkw…`), trocados para `kkw`.
- Especiais: a preparação da luta fica no objeto global (`*(gp-0x1F0)`), por jogador em
  `+jogador*0x28` (`+0x40` personagem, `+0x30/+0x34` posições na tabela `0x5AC2E0`, que valem
  2·personagem e 2·personagem+1). Para o 8 a seleção escreve 2 e 3 (Naruto); a camada de mods
  corrige para 16 e 17 (`2kkscha0/1`).

**Pendências:**
- Golpes sem dano (caixas de acerto) e ultimate (tela branca e volta).
- Retrato (`3KKS3PCT` incompleto) e textos dos jutsus.

## Estudo da ROM custom "NSUN6 Alpha" (Narutimate Modding), 23/11

ROM feita pelo grupo Narutimate Modding (créditos no `CHANGELOG.TXT` dela) sobre a versão
americana (`SLUS_556.06`). Ela traz personagens de outros jogos da série (Ultimate Ninja Heroes 3
e Ultimate Ninja 4). Uso aqui: **só estudo**, como no projeto do amigo. Nada dela entra no nosso
código nem no Git (`dump_iso_custom/` está no `.gitignore`); se um dia quisermos usar algo deles,
pedimos ao grupo.

O que aprendemos sobre como eles fizeram:

- **Um módulo de programa novo**, `PRG\MOD.BIN` (formato MWo3, como `BTL.BIN`), carregado em
  `0x940000`, logo depois da área dos módulos de batalha. O carregador de módulos do programa
  principal termina pulando para dentro dele. O `FLIST.DIR` da ROM lista esse arquivo.
- **163 desvios** no programa principal: instruções do jogo trocadas por `jal`/`j` para funções
  do módulo novo. Os endereços da versão americana ficam quase iguais aos da nossa europeia
  (diferença de 0 a 4 bytes nesses trechos), o que permitiu casar a maioria com o nosso programa.
- Os desvios caem exatamente nos acessos às tabelas por personagem que fomos encontrando:
  - tabela de lutadores `0x5AC8C0/+4` (leituras em `0x21EA6C`, `0x21F7C0`, `0x220638`,
    `0x220854`, `0x220E00`, `0x2222E8`, `0x351D54` na nossa versão);
  - tabela de especiais `0x5AC2E0/+4` (funções em `0x312610`…`0x3128B0`);
  - nomes de arquivo por personagem: `0x418790` (modelo), `0x418DB0` (3eye), `0x4193D0`
    (retrato) e a tabela de códigos `0x419550`, inclusive nos lugares onde o jogo monta nomes
    com o código (`modename/mode2%s.ccs`, `loading/...`);
  - pacote de som por personagem (`0x1D8800`, tabela `0x4156B0`);
  - bytes de desbloqueio do save (chamadas a `0x1E94A0`/`0x1E94B0` em `0x1FBDA0`…`0x1FBFF0`);
  - partes do módulo de batalha que leem dados por personagem (`0x6C51F0…`).
- Ou seja: cada acesso a uma tabela por personagem foi trocado por uma função que entende uma
  tabela **maior**, com os personagens novos no fim. É a mesma ideia que usamos no Kakashi
  clássico, só que sistemática. Os personagens portados também ganharam **código próprio** no
  módulo (comportamento, golpes), não só arquivos.
- Muitos outros desvios (`0x9417F0`, chamado no lugar de `mtc1 $zero,$f12`) são da tela larga
  e de ajustes gerais citados no changelog, não de personagem.

### O que isso sugere para o nosso porte

1. **Camada de personagens estendida** (nossa, em C++ no motor): em vez de um ajuste por tabela,
   um registro de personagens novos, cada um com seus dados (código, arquivos, som, lutador,
   especiais, cena do ultimate, casa na grade), aplicado nos pontos da lista acima. Os pontos de
   leitura viram ganchos (sondas) que trocam o resultado para os personagens novos.
2. **Comportamento**: o jeito "de verdade" é trazer o código da classe do lutador do UN3
   (módulo `BATTLE.BIN` do UN3) e ligar as chamadas dele às funções equivalentes do UN5. Os dois
   jogos usam o mesmo motor; o trabalho é casar função por função (como fizemos agora entre a
   ROM americana e a nossa), e o nosso tradutor pode traduzir esse código como mais um módulo.
3. **Skins** (como o sistema de skins deles): mais simples que personagem novo, porque troca só
   os arquivos de corpo e animação de um personagem que já existe.

### Descoberta (23/11, 3h): o moveset é dado, não código

- No UN3 o Kakashi clássico tem o mesmo esquema de lutador do UN5: tabela de lutadores em
  `0x484730` (8 bytes: criador, bloco), bloco em `0x3B5060` (`[8, nome, "2kksbod1.ccs",
  tabelas…, 0x2E itens…, 0xB2 itens…]`), registro em `0x3B5140`, construtor em `0x1E4560` quase
  igual ao do Kakashi Shippuden no UN5 (`0x2D0350`).
- A "classe" dele tem só 10 funções; 8 são da classe base comum e 2 (`0x1E4630`, `0x1E46B0`) são
  dele, pequenas. **Golpes, dano, quadros e animações ficam nas tabelas apontadas pelo bloco**
  (cerca de 20 KB de dados, `0x3B0450`…`0x3B5240` no UN3; no UN5 o Kakashi Shippuden ocupa um
  trecho de tamanho parecido, `0x52D200`…`0x5326A0`).
- Nesse trecho do UN3: 9 ponteiros internos e algumas centenas de valores que caem na faixa de
  endereços do UN3 (muitos devem ser números, não ponteiros; os reais apontam para dados comuns
  em `0x4D4xxx` e para algumas funções). Cada ponteiro externo real precisa do equivalente no UN5.
- **Memória:** na nossa versão europeia o heap começa em `0x928900` (fim dos módulos de texto) e
  a faixa `0x928900…0xA28900` está em uso. A ROM americana do mod tem o início do heap em
  `0xA28900`: eles empurraram o heap 1 MB para cima para abrir espaço para o `MOD.BIN` em
  `0x940000`. Para colocar dados de personagens portados, podemos fazer o mesmo (achar a
  constante do início do heap e subir).

**Próximo passo do porte (caminho "de verdade"):**
1. Abrir espaço: subir o início do heap (ajuste de código) e conferir que o jogo roda igual.
2. Comparar campo a campo o bloco e as tabelas do Kakashi Shippuden (UN5) com os do clássico
   (UN3), para confirmar que o formato é o mesmo e achar onde mudou.
3. Copiar o trecho de dados do clássico para o espaço novo, corrigindo os ponteiros (internos:
   deslocamento; externos: equivalente no UN5), e apontar a entidade do 8 para esse bloco.
   Com isso ele usa os próprios golpes e as próprias animações do UN3.

### Comparação do bloco do lutador UN3 × UN5 (23/11, 3h)

Bloco do Kakashi Shippuden (UN5, `0x5325C0`) e do Kakashi clássico (UN3, `0x3B5060`), 0xE0 bytes:
mesmo formato campo a campo.

| campo | conteúdo | UN5 (kkw) | UN3 (kks) |
|---|---|---|---|
| `+00` | número do personagem | 70 | 8 |
| `+04`, `+08` | nome; arquivo de animações | ponteiros | ponteiros |
| `+0C…+1C` | 5 tabelas | `0x52D200…` | `0x3B0450…` |
| `+28/+2C` | quantidade e tabela, itens de 0x54 bytes | 0x30 | 0x2E |
| `+38/+3C` | quantidade e tabela de golpes, itens de 0x4C bytes | 0xBA | 0xB2 |
| `+44/+48` | quantidade e lista de números de 4 bytes | 0x9D | 0x9A |
| `+58…+DC` | parâmetros em ponto flutuante (velocidade, pulo, distâncias…) | valores próprios | valores próprios |

Conclusão: o formato dos dados de lutador é o mesmo; os tamanhos dos itens batem. Portar o moveset
do UN3 é copiar esses dados e corrigir os ponteiros, sem traduzir código.

**Espaço preparado:** `mods\codigo.txt` sobe o início do heap de `0x928900` para `0xA28900`
(4 lugares: `0x100120`, `0x1001D0`, `0x118CCC`, `0x5E3A08`), deixando 1 MB livre em
`0x928900…0xA28900` para os dados dos personagens portados.

### Primeira tentativa do porte de dados (23/11, 3h15)

- `mods\kks.lutador` (gerado aqui: trecho `0x3B0450…0x3B5150` do UN3, 24 KB, carregado em
  `0x928A00`, bloco em `0x92D610`): 9 ponteiros internos, 785 para textos (copiados junto) e 3
  funções de golpe ligadas às do Kakashi Shippuden (`0x1E46F0→0x2D1380`, `0x1E4770→0x2D1460`,
  `0x1E4A00→0x2D1CF0`). A camada de mods carrega e aponta o 8 para ele (`write_fighters()`).
- Resultado: carrega sem travar, mas o clássico fica sem golpes e depois **invisível**.
  - As tabelas de golpe (itens de 0x4C) têm o mesmo formato; uma diferença: `+04` vale
    `0x0133xxxx` no UN5 e `0x0100xxxx` no UN3 (campo novo ou bandeiras do UN5).
  - Os nomes das animações dos golpes ficam fixos no código do Kakashi Shippuden (122
    `ANM_pkkw…`), não nas tabelas.
- Voltou para o estado que funciona (cópia da ficha do Shippuden, visível e se movendo). A ficha
  portada ficou em `mods\guardado\kks.lutador`; o `mods\kks.lutador` ativo é um texto inválido
  (a camada de mods ignora).

**Para a próxima sessão:** descobrir o que deixa o lutador invisível com a ficha do UN3:
comparar as 5 tabelas de `+0C…+1C` (provavelmente modelos/partes visíveis e estados) e o campo
`+04` dos golpes; trocar uma tabela por vez da ficha do Shippuden para a do clássico, até achar a
que quebra.

### Marco (24/11): coluna nova na seleção de personagens

- A tela de seleção comporta até 50 colunas de 2 casas (`+0x24` do objeto da tela guarda a
  quantidade), mas o montador da grade (`0x3CDCD0`) só percorre 31: `sltiu s2,0x1f` em `0x3CDD80`.
- `mods\codigo.txt` troca esse limite para 32 (`003cdd80 2e43001f 2e430020`). A lista da grade
  (`0x5DD610`, 8 bytes por coluna) já tinha 8 bytes zerados em `0x5DD708`, que viram a coluna 32.
  A tabela de bytes logo depois (`0x5DD710`) é a grade de cenários e não muda.
- `kakashi-classico.patch` grava o 8 em `0x5DD708`. No jogo, essa palavra aparece na **casa de
  baixo** da coluna nova; a de cima (id 0) mostra o símbolo da Folha e não pode ser escolhida.
  Para um segundo personagem novo, basta gravar o id dele em `0x5DD70C`.
- Resultado no teste: funcionou de primeira. Zabuza voltou à casa dele, os dois Kakashis são
  escolhíveis e lutam. O retrato da casa nova ainda é o do Naruto clássico.
- Para mais de 32 colunas: a lista precisa ser movida para outro lugar (os bytes seguintes são a
  grade de cenários), e o limite vai até 50.

### Segundo estudo da ficha (24/11): o que se aproveita e o que precisa traduzir

Comparando a ficha do Kakashi do UN3 com a do Kakashi Shippuden do UN5, campo por campo:

| Parte | UN3 → UN5 | O que fazer |
|---|---|---|
| `+0C…+1C` cinco tabelas | iguais; só muda `kks`/`kkw` nos nomes e as 3 funções (`+18` no fim e `+1C`) | copiar; funções viram as do Kakashi Shippuden na mesma posição (o UN5 tem uma 4ª, opcional, que não usamos) |
| `+48` lista de animações | mesmo formato (ponteiros para `ANM_…`); 35 primeiras são as comuns (`pcmn`), iguais nos dois | copiar; textos comuns apontam para os do UN5, os do `kks` vão junto |
| `+3C` golpes (0x4C) | mesmo formato; 118 golpes casam campo a campo | copiar; `+28`/`+40` são textos; `+04` é a velocidade em 8.8: UN5 = UN3 × 1,2 |
| `+2C` comandos | **tamanho diferente**: UN3 0x64 (7 nomes por idioma + 1 palavra), UN5 0x54 (2 nomes + 2 palavras); as 17 palavras finais são iguais | reescrever cada item; cabeçalho UN5 = `(0x8000|id)<<16 | índice` e `bandeiras<<16 | id` (bandeiras UN3 `0x10`→`0x8C`, `0x11`→`0x8D`) |
| `+58…+DC` física | 14 valores do UN5 = UN3 × 1,2 (velocidades, pulo, distâncias) | multiplicar por 1,2, como o próprio UN5 fez |

- **Nenhum nome é usado pelo código:** os 123 nomes `kkw` do UN5 só são apontados por dados (119
  pela ficha, 3 pela tabela de materiais do rosto). Então a ficha do UN3 com os nomes `kks` funciona
  com os **arquivos originais do UN3**, sem renomear nada.
- **Por que a primeira tentativa falhou:** os comandos foram copiados com 0x64 bytes e lidos com
  0x54 (tudo desalinhado), e os arquivos ativos estavam renomeados para `kkw` enquanto a ficha
  procurava `kks` (por isso invisível).
- O UN5 já tem, para o número 8, a tabela de materiais do rosto (`MAT_kkseye1…`) e os arquivos
  `3kks3eye.ccs`/`3kks3pct.ccs` no próprio disco.
- `BIN_skldamoffs_2xxxcha0` (deslocamentos de dano dos especiais) existe só para alguns
  personagens no UN5; o do Kakashi clássico não tem e não é obrigatório.

**Ferramenta:** `kit-mods/portar_lutador.py UN3.elf UN5.elf motor-un5/mods/kks.lutador` gera a ficha
convertida (20.772 bytes em `0x928A00`, bloco em `0x92D330`: 178 golpes, 154 animações, 46
comandos). Os arquivos `1kksbod1`, `2kksbod1`, `2kkscha0`, `2kkscha1` em `mods\` voltaram a ser os
originais do UN3; os renomeados ficaram em `mods\guardado\nomes-kkw-*.ccs`.

### Teste em jogo (24/11, 1h40–2h20)

- **Funciona:** corpo e animações do UN3, quase todo o moveset, acertos e dano. Trás + bolinha
  empurra para trás depois da tradução dos índices de tabelas gerais (`convert_command` no
  `portar_lutador.py`; 99,2% dos campos iguais ao UN5 nos 35 personagens comuns).
- **Diferenças UN3 → UN5 que todo personagem teve:** 1 comando novo na posição 20 (entrada
  `0x04000000`) e 7 golpes novos num bloco (posição 89–98, depende do personagem). O clássico
  ainda não tem os dois.
- **Jutsus:** o Customize Jutsu grava em `+0x30`/`+0x34` do jogador casas da tabela `0x5AC2E0`
  (2 por personagem). Kakashi Shippuden com o Fireball do Itachi = 140 e 143. `+0x30` é o
  jutsu 1 (cima + bolinha), `+0x34` o jutsu 2 (baixo + bolinha). `mods\jutsus.txt` escolhe os
  do clássico (`kks 16 143` testado: o Fireball sai no baixo + bolinha). A tela mostra lixo
  no clássico porque a lista de nomes do número 8 não existe no UN5.
- **Código próprio do personagem:** as 3 funções do Kakashi do UN3 (`0x1E46F0`, `0x1E4770`,
  `0x1E4A00`) não equivalem às do Shippuden (`0x2D1380`, `0x2D1460`, `0x2D1CF0`): reagem a outros
  estados de golpe (4, 5, 6, 25 contra 6, 23…36). Por isso o jutsu 1 (cena) trava e o ultimate
  fica branco. Caminho: portar essas funções (≈310 instruções) com as chamadas trocadas pelas
  equivalentes do UN5 e um jeito de o recompilador incluir código novo.
- **Kunai:** `0x2D1380` (função da tabela `+0x18`, a da kunai) só age se o dono (`+0x68`) for 70.
  A sonda em `0x2D1398` faz o 8 passar (o registro confirma), mas a kunai ainda não aparece:
  há outra conferência. Personagens do UN5 com arma na tabela `+0x18`: 10 (Haku), 39, 70, 86.
- **Achado:** o módulo de batalha (`BTL`, em `0x6C6D00`) ainda tem código que trata o 8 igual ao
  70 (`0x825684`: `lw v1,0x68(a0)`; aceita 8 ou 0x46). Sobra do Kakashi clássico no UN5; outros
  pontos assim podem ajudar a religar o que falta.

### Pastas do disco na memória: capacidade real (24/11)

Cada pasta do `DATA.CVM` carregada é um bloco do heap do jogo:

| Endereço | Conteúdo |
|---|---|
| `t-0x30` | cabeçalho do bloco do heap (anterior, próximo, **tamanho** em `t-0x20`, 8) |
| `t-0x18` | quantidade de entradas (o "handle" que o jogo passa ao abrir arquivos) |
| `t-0x14` | **capacidade** em entradas |
| `t-0x0C` | `"VOL"` |
| `t` | entradas de 48 bytes (`.`, `..`, nomes em ordem alfabética) |

A capacidade é `(tamanho - 24) / 48`, e não `tamanho / 48` como a camada de mods supunha: com a
pasta "cheia" ela escrevia uma entrada a mais, por cima do cabeçalho do bloco seguinte. Isso
explica a trava em 6% (pasta das cenas `Dnn_..`) e o `2KKSCHA1` aparecendo no cabeçalho do bloco
seguinte num retrato da memória de 22/11.

Vagas reais num jogo recém-aberto: personagens (`1xxxbod1`, `2xxxbod1`, `chaN`) 3; segunda pasta
com `2xxxbod1` 2; retratos 2 (+1 com o `3KKW3PCT` só substituído); recortes do ultimate 3; cenas
de ultimate 2. Para caber mais de um personagem, a camada de mods tira da pasta de personagens
modelos que só o Master Mode usa (personagens sem lutador no UN5: `asm`, `jry`, `krn`, `orc`, `szn`,
`tnd`, `kbt`), um por vez e só quando falta vaga.

### Naruto Shippuden do UN4 como personagem 74 (`nr4`)

- Ficha: `kit-mods/portar_lutador.py SLES_554.81 SLES_556.05 mods/nr4.lutador --jogo un4 --id 57
  --novo-id 74 --codigo nrw nr4 --modelo 57 --carga 0x930000`. Conferência: convertendo o 57 do UN4
  sem trocar número, os 49 comandos saem idênticos aos do UN5 (931 de 931 campos).
- Arquivos do UN4 com o código interno trocado `nrw` → `nr4` (2.530 nomes nos índices dos CCS).
- O 74 estava na lista de excluídos da seleção (`0x1FE50C`, `mods\codigo.txt`) e na tabela de
  materiais do rosto (`0x5B4E40`, 12 bytes por personagem) apontava para `MAT_chv...`.
- O construtor do 57 (`0x29F530`) lê o registro fixo `0x4E9410`, como o do Kakashi Shippuden: a
  camada de mods agora tem uma tabela de modelos (70 e 57) e troca o registro para cada novo.
- O código do Naruto Shippuden confere 28 vezes se o dono é o 57 (`kIdChecks` em `mods.cpp`);
  com `aceita` no `personagens.txt` o 74 passa nessas conferências.


## Código portado: o Naruto do UN4 com o código dele

Até aqui o personagem novo rodava o código do personagem do UN5 em que ele era feito
(o Naruto do UN4 sobre o código do Naruto do UN5). Isso explica o que dava errado: o
direcional para cima chama a sombra do UN5, os especiais procuram peças do modelo que o UN4
não tem. Agora o código do próprio UN4 é traduzido para o UN5.

**religar.py** compara os dois executáveis. As duas versões vêm do mesmo código, então:

- funções: 3139 idênticas na mesma ordem; com semelhança e o grafo de chamadas (se duas
  funções correspondem, as chamadas alinhadas dentro delas também), ~9000 de 9197 ganham par.
  Conferência independente: os construtores dos lutadores (tabela de lutadores, mesmos
  números nos dois jogos) batem em 67 de 77; os 10 restantes são personagens trocados entre
  os jogos;
- dados (lui/addiu) e variáveis do gp que correspondem (4400 e 280);
- campos: o lutador do UN5 tem os mesmos campos em outros lugares (0x186..0x1E0 +8,
  0x2E0..0x1150 +0x10, campos do Naruto 0x5DB4.. -0x300, o lutador encolheu de 0x5E60 para
  0x5B60). O mapa sai de seguir de onde veio cada registrador (o próprio lutador, um ponteiro
  lido dele, o que uma função devolveu) e comparar com a mesma instrução no UN5.

**portar_codigo.py** copia o trecho do personagem (0x292DE0..0x298530, 20 funções, 22 KB)
para 0x938000 e refaz cada instrução que aponta para fora: 250 chamadas, 26 endereços,
48 do gp (41 constantes achadas pelo valor), ~900 campos, o tamanho do lutador, 2 estados da
tabela comum (+2, como nos comandos) e as 25 conferências de tipo (lw x,0x68 / li 57 -> 74).
A tabela virtual e os dados só dele (registro da ficha, tabelas de números) vão juntos.
Conferência com a versão do Naruto do UN5 nas instruções alinhadas: 621 campos batem, 23
diferem (alinhamento trocado, a conferir no jogo). As constantes passadas para a função que
procura o Lee (67) ficam como no UN4.

O código vai no mesmo .lutador (versão 2: o cabeçalho traz o construtor) e o tradutor o
conhece como uma janela de código, igual às do jogo (mods\codigo-portado\00938000_NR4.bin,
copiado para dados-locais pelo construir.bat). Testado aqui: o eerecomp analisa 5558 das 5588
palavras como código e gera as duas unidades.

## Memória extra do motor (24/11)

O jogo enxerga os 32 MB do PS2 e reparte tudo sozinho. Pôr os personagens portados dentro
desses 32 MB deu dois problemas: subir o heap pela metade (o alocador da biblioteca tem a
própria variável em 0x40F774, que continuava em 0x928900) fazia o jogo guardar coisas por cima
dos nossos dados e travar na abertura; subir de verdade tirava 1 MB do jogo, e a luta do
Kakashi ficava sem memória (break em 0x118B3C, no alocador).

Agora o motor tem 64 MB: os 32 MB do jogo, iguais ao original (a chamada do sistema que diz o
tamanho da memória continua respondendo 32 MB, e o heap do jogo vai até 0x2000000 como sempre),
e mais 32 MB que só os mods usam (0x2000000..0x3FFFFFF). Kakashi clássico em 0x2000000, Naruto do
UN4 em 0x2008000, com o código dele em 0x200E000. O codigo.txt não mexe mais no heap.

## Especial do Minato: um "despertar" comum a todos (25/11)

Ideia vinda dos testes: o especial do Minato (personagem 39, código `fou`) não troca modelo nem
animação, só dá um buff com aura. Se for genérico, serve para o Kakashi clássico no lugar do
jutsu de cena que trava.

Fotos da memória (F8, `gravar-sessao-fotos.bat`) com e sem a aura, Minato contra Naruto no
modo treino. O lutador do jogador 1 estava em `0xD6A1A4` (o bloco do personagem é copiado em
`+0x68`). Só estes campos ligam e desligam com o especial (no Naruto ficam sempre no normal):

| campo | com aura | depois |
|---|---|---|
| `+0x3C` | bit `0x20000000` ligado | desligado |
| `+0x164` / `+0x168` | `0x002D0002` / 1 | `0x002C0000` / 0 |
| `+0x188` | 1,15 (multiplicador) | 1,0 |
| `+0x8A0..+0x8A8` | 1 e o objeto do efeito da aura | 0 |

Vigia nesses campos (`gravar-sessao-vigia-minato.bat`): NAO CONCLUSIVA. A vigia usa endereco
fixo e, nessa segunda luta, o lutador nao ficou no mesmo lugar: em `+0x188` apareceram inteiros
(-4, 4) em vez do 1,15, e as escritas em `+0x168` vieram de `0x227EA4`, dentro do tratamento de
golpes (funcao `0x239A20` e vizinhas), nao de um despertar. Proximo passo: uma vigia que siga o
lutador do jogador 1 sozinha (o mods.cpp acha o lutador a cada luta) e registre toda escrita
nesses campos com o codigo que escreveu; com isso, achar o que liga o despertar e quem o tem.

Segunda vigia, sem golpes (sessao 25/11 04:07): o lutador estava no mesmo lugar. No quadro em
que o especial liga, tudo vem de codigo comum dos lutadores: `+0x164` = `0x002D0002` escrito em
`0x24D270` (funcao `0x24CEF0`), a marca `0x20000000` de `+0x3C` ligada em `0x2148B0`, a aura
criada por `0x30FC08` -> `0x71ECC0` (modulo de batalha) e o 1,15 lido em `+0x188` logo depois.

Esclarecimento: Y + bolinha e o ULTIMATE (ougi). No Kakashi Shippuden ele ataca e abre a cena
com o jutsu; o despertar (Mangekyo) e segurar para cima. O ultimate do Minato e so o buff com
aura, sem cena. A ideia: dar ao Kakashi classico o ultimate do tipo do Minato no lugar da cena
(que nao portamos). O tipo do ultimate nao esta na ficha que convertemos (bloco de 0xE0): falta
achar onde o jogo guarda o ultimate de cada personagem (provavel `ougi.ccs`, carregado em toda
luta, ou uma tabela por personagem lida pelo codigo comum acima) e apontar o do personagem 8
para o do 39.

### Tabela de ultimates (achada em 25/11)

- `0x5B7460 + 4*personagem`: ponteiro para a lista de ultimates do personagem (meia-palavra com a
  quantidade e depois os numeros dos ultimates, um por nivel de chakra). O personagem 8 (Kakashi
  classico) tinha 0: sem lista, o Y + bolinha dele procurava um ultimate que nao existe e travava.
- Os ultimates sao registros de 20 bytes (`0x3D20F0`: base em `0x5BAA50`, por idioma): `+0` nome,
  `+4` numero da cena (-1 = sem cena), `+6` nivel, `+8` tipo (3 = com cena, 7 = "Chakra Release",
  o buff com aura), `+0xE` estado que o lutador recebe (0x2C/0x2D...). Leitura em `0x37F710`
  (personagem, nivel) e escolha em `0x24CEF0` (tipo 7 vai para `0x24D278`).
- O personagem 88 tem Chakra Release nos tres niveis (ultimates 203, 204 e 205), lista em `0x6118E8`.

Teste: `mods\kakashi-classico.patch` aponta a casa 8 para a lista do 88 e
`mods\kakashi-classico-ultimate.patch` copia os golpes 13 a 25 do Minato (os golpes do Chakra
Release) para a ficha do Kakashi classico. Resultado: o Y + bolinha deixou de travar e ele faz a
animacao de concentrar chakra, mas nao gasta chakra, nao ganha o buff nem a aura. O caminho comum
(`0x256300` no vtable, igual no Minato, no Naruto e no Kakashi Shippuden) e o mesmo; falta achar a
condicao que nao se cumpre. Proximo passo: a mesma vigia (`PS2_WATCH_MUDANCAS`) nos campos do
lutador do Kakashi classico durante o Y + bolinha, comparando com a sequencia do Minato (+0x18A
= estado, marca `0x20000000` em +0x60, aura). Suspeita: a entrada da lista de comandos (ficha
+0x28/+0x2C) que puxa o golpe 13 tambem carrega dados do ultimate, e a do Kakashi veio do UN3.
