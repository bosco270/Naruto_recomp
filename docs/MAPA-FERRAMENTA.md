# Mapa da ferramenta de golpes (fase 1)

Montado em 01/12/2026 no modo treino, com o Kakashi Shippuden (personagem 70) como base.
Os nomes dos golpes **não** ficam aqui: a ferramenta lê direto da cópia do jogo de cada um.

## Ideia

Um painel por cima do **modo treino** (abre com uma tecla), com mouse, teclado e controle.
A pessoa escolhe um personagem, vê a lista de comandos dele, mexe e testa na hora.
Fase 1: golpes, combos e especiais. Visual e roupa ficam para a fase 2.

## Os controles do jogo (o que a pessoa aperta)

| Botão | O que faz | Onde está no jogo |
|---|---|---|
| Bolinha | Ataque: combos no chão e no ar | Comandos com entrada `0x1` |
| Cima, cima, bolinha | Jutsu 1 | Comando 1, entrada `0x40000` |
| Baixo, baixo, bolinha | Jutsu 2 | Comando 3, entrada `0x80000` |
| Triângulo, depois bolinha | Ultimate: △ acende a aura de chakra; ○ faz o golpe de tentativa; se acertar, começa a cena do ultimate. O △ não serve para mais nada | Comando 0, entrada `0x10000` |
| Segurar baixo (parado) | Carregar chakra (enche a barra de cima) | Golpes `0x1A`.. |
| Segurar cima (parado) | Provocação; no Kakashi fala uma frase e liga o Mangekyo Sharingan | Animação `prv`, comando 21 |
| Quadrado | Arremessar o item | Comandos 10 a 18, entradas `0x1000` / `0x2000` / `0x4000` |
| X | Pular | |
| L1/R1, L2/R2 | Defender, chamar ajudante, trocar item (o usuário pode inverter) | |

## Como a ficha guarda um combo

Cada comando tem 0x54 bytes. Os campos que importam para a ferramenta:

| Onde | O que é | Exemplo do Kakashi |
|---|---|---|
| `+0x10` | Botão que dispara | `0x1` = bolinha |
| `+0x14` (byte baixo) | Grupo do combo: chão/ar e direção segurada | `05` chão sem direção, `06` ar sem direção |
| `+0x24` | **dano (confirmado)**: o contador do treino mostra este número × 126. Kakashi: 0,015 (1º soco), 0,02, 0,03, 0,05 (finalização). Teste 4: 0,15 → 18,9; o combo de 3 deu 25,2 = 18,9 + 2,52 + 3,78 |
| `+0x28` | multiplicador? (1,0 na maioria; 1,25 no Rolling Fang) — a testar |
| `+0x18` | Passo do combo e o comando anterior | `0x0318` = 3º passo, vem do comando `0x18` |
| `+0x1C` | Direção pedida na finalização | `0x0200`, `0x0400`, `0x4000`, `0x8000` |
| `+0x40..+0x48` | Golpes que o comando usa | números de golpes (0x4C bytes cada) |
| `+0x50` | Número do comando | |

Com o "comando anterior" a ferramenta desenha a árvore sozinha.

**Direções** (campo `+0x1C`, conferido com a lista de comandos do modo treino):

| Bit | Direção |
|---|---|
| `0x0200` | cima |
| `0x0400` | baixo |
| `0x1000` | frente (segurada antes de bater) |
| `0x2000` | trás (segurada antes de bater) |
| `0x4000` | frente (na finalização) |
| `0x8000` | trás (na finalização) |

O byte baixo do `+0x1C` diz chão (`1x`/`2`) ou ar (`4`).

**Kakashi, conferido no jogo:**

| Comandos | Botões | Tipo |
|---|---|---|
| 22 → 23 → 24 | ○ ○ ○ | combo do chão |
| 25 | ○ ○ ○ ↑+○ | finalização |
| 26 | ○ ○ ○ →+○ | finalização |
| 27 | ○ ○ ○ ↓+○ | finalização |
| 28 | ○ ○ ○ ←+○ | finalização |
| 29 → 30 | ↑+○ ○ | combo curto |
| 31 → 32 | ↓+○ ○ | combo curto |
| 33 → 34 | →+○ ○ | combo curto |
| 35 → 36 | ←+○ perto do oponente | **agarrão no chão** ("Ground Throw"): 35 tenta, 36 é quando pega |
| 45 → 46 → 47 | no ar: ○ ○ ○ | combo do ar |
| 37 → 38 → 39 | no ar: ↑+○ ○ ○ | combo do ar |
| 40 → 41 → 42 | no ar: ↓+○ ○ ○ | combo do ar |
| 43 → 44 | no ar: ←+○ perto do oponente | **agarrão no ar** ("Air Throw") |
| 1 | ↑ ↑ ○ | jutsu 1, gasta chakra |
| 3 | ↓ ↓ ○ | jutsu 2, gasta chakra, pode carregar |
| 0 | △ ○ | ultimate, precisa de 1 barra de chakra ou mais |

Por isso o "para trás" só sai perto do oponente: é um agarrão (entradas `0x100` = tentar, `0x200` = pegou).

**A tela de comandos do modo treino** já monta essa lista sozinha: nome, uma etiqueta em azul
(tabela de etiquetas em `0x8F49D0`: "While jumping", "Ground Throw", "Consume Chakra", "Nor. Ultimate Jutsu"…)
e os botões desenhados. A ferramenta pode mostrar igual, lendo os mesmos dados.
O nome do ultimate não está na lista de nomes dos comandos: vem do registro do ultimate (tabela em `0x920610`).

**Interface da luta** (para o painel não cobrir): à esquerda o item atual com L2 (balão de
pensamento ao trocar, quantidade), à direita a barra do ajudante com R2 (2 usos com a barra cheia).

Outros comandos ainda sem explicação: 2 (sem botão), 4 a 9 (entradas `0x100000` a `0x400000`),
10 a 18 (quadrado, 3 x 3), 19 (entrada `0x2`), 20 (entrada `0x4000000`), 21 (modo despertado).

## Do comando para os golpes

O campo `+0x50` do comando é o **primeiro golpe** da sequência dele; a sequência vai até o primeiro
golpe do comando seguinte. No Kakashi: comando 0 = golpes 0 a 3, comando 1 = 4 e 5, comando 22 = 0x65 a 0x67.
Uma sequência típica: **ataque** (`pnc10`), **recuperação** (`pnc12`) e um golpe vazio (`0xFFFF`) de fim.

## O golpe por dentro (0x4C bytes) — leitura da ficha, a confirmar no jogo

| Onde | O que parece ser | Exemplo (1º soco do Kakashi) |
|---|---|---|
| `+0x00` | animação (número na lista de nomes da ficha) e opções | `pnc10` |
| `+0x04` (metade de cima) | ? (307 na maioria dos golpes). **Não é o dano** (teste 3: ×12 não mudou nada) | 307 |
| `+0x08` | metade de cima: ? (6, 4, −1, −2; 0x7FFF = sem acerto). −2 no 2º golpe não mudou nada visível (teste 3). Metade de baixo: opções (0x102, 0x202, 0x402) | `0x0006`, `0x0102` |
| `+0x0C` | **o quanto o personagem avança** durante o golpe (confirmado: 24 → 150 fez o Kakashi atravessar a tela no 2º golpe) | 30 |
| `+0x10` | provavelmente o quanto ele sobe (só o Flying Swallow, que é para cima, tem) | 0 |
| `+0x14` | tempo de mistura entre animações? | 0,3 |
| `+0x18` | velocidade da animação | 1,0 |
| `+0x1C..+0x30` | **acerto 1**: tipo, quadros (início/fim), raio (**confirmado**: 600 acerta de longe), osso, deslocamento | quadros 5 a 7, raio 40, antebraço esquerdo |
| `+0x34..+0x48` | **acerto 2** (mesmo formato) | — |

**A caixa de acerto é uma esfera presa num osso do esqueleto.** O golpe diz qual osso (ponteiro para o
nome, ex.: `OBJ_2cmn00t0 l forearm`, `r foot`, `l foot`, `r finger0`, `pelvis`, `spine`), o raio e os
quadros em que vale. Para desenhar, o painel precisa da posição do osso naquele quadro (vem do motor).

Testes (01/12): avanço confirmado (teste 1); raio confirmado (teste 2); dano não está no golpe (teste 3); **dano está no comando, `+0x24`** (teste 4).

## A luta usa uma cópia (foto de 01/12)

Quando a luta começa, o jogo copia os comandos e os golpes da ficha para a memória da luta e grava
onde ficaram na própria ficha: `+0x30` = cópia dos comandos, `+0x40` = cópia dos golpes (as listas
originais continuam em `+0x2C` e `+0x3C`). A luta lê só a cópia. Por isso o painel escreve nas duas:
na cópia para valer na hora, na ficha para valer na próxima luta; o "Salvar" grava a ficha em patch.

## Golpe de outro personagem (testes 5 e 6, 01/12)

- O jogo **só procura a animação no arquivo do próprio personagem** (`2???bod1.ccs`): apontar o 1º soco
  do Kakashi para uma animação do Naruto, com o Naruto na luta, deixou o Kakashi parado (o dano saiu).
- **Copiando a animação para dentro do arquivo do Kakashi** (`kit-mods/animacao.py`), o Kakashi fez o
  Charging Kick do Naruto (`ANM_pnrwkcn10`) perfeito. Todos usam o esqueleto comum `OBJ_2cmn00t0 ...`;
  as peças só do Naruto (jaqueta `cloth1/2`, faixa da bandana, cauda, `dummy02`) são ignoradas.
- Formato da animação no CCS: tabela de nomes (0xCCCC0002: arquivos de 32 bytes, nomes de 30 + u16
  arquivo); bloco = 0xCCCC0A00 (osso, pai, osso do esqueleto comum) + 0xCCCC2000 (pose) + 0xCCCC0700
  (quadros-chave: pedaço 0xCCCC01xx por osso, começando pelo número dele; 0xCCCCFF01 por quadro).
- Evite animações com clone (ex.: `pnrwkcn30` usa o esqueleto `2nrwbsn1` do clone).

### Trocar a animação de um golpe ao vivo (testes 7 e 8, 02/12)

- **Não aumente a lista de animações** da ficha (+0x44/+0x48): as primeiras posições são animações
  comuns (apanhar, cair...) que o jogo usa por número fixo; com 158 posições a luta quebrou (teste 7).
- A ficha guarda em **+0x4C a lista de animações prontas** da luta (uma por posição). E o jogo registra
  **todas** as animações do arquivo pelo nome (registro de 8 em 8 bytes: nome `ANM_...`, +0x2C = a
  animação pronta), inclusive as que nenhum golpe usa. Cada animação pronta tem em +0x08 a marca do
  arquivo de onde veio (as do oponente, mesmo com o mesmo nome, têm outra marca e não servem).
- O painel troca a posição do golpe na lista pronta (vale na hora) e o nome na ficha (vale na próxima
  luta e vai no Salvar). Teste 8: o 2º golpe do Kakashi com o Charging Kick do Naruto funcionou.

Feito em 02/12: veja "A ferramenta hoje" logo abaixo.

## A ferramenta hoje (02/12)

**Modo simples e Avançado.** No simples aparecem nome, botões, dano, avanço, alcance e o botão
**Trocar** em cada golpe de ○; a caixa **Avançado** mostra osso, quadros, animação e o Laboratório.

**Trocar um golpe inteiro.** Os golpes de um comando vão do primeiro (+0x50) até o começo do próximo
trecho da lista (o menor +0x50 maior que ele). A troca copia, posição por posição:
- do golpe, as palavras +0x04..+0x48 (tipo, avanço, alcance, quadros, osso, segundo acerto);
- o nome da animação na ficha (+0x48), só das animações próprias do dono (`ANM_p<cod>...`) e só quando
  a posição não é usada por golpe de outro comando;
- do comando, +0x24..+0x3C: dano, multiplicador e o tipo da ação com o alcance (o trás + ○ do
  Shikamaru é tipo 5 com alcance 10000: lança o papel-bomba).
Se a animação já está no arquivo do personagem, vale na hora; senão vai para o Laboratório.

**O que dá para levar** (`mods\laboratorio-catalogo.txt`, feito uma vez pelo `laboratorio.py`): cada
animação que usa mais que o esqueleto comum é marcada `clone` (esqueleto `2???bsn`), `objeto` (kunai,
arma, efeito) ou `nao` (seção que o transplante não conhece, ex.: `pnrwpnc50`). O rastro do golpe
(`?kiseki`) não conta. `hol` são os agarrões. O Shikamaru Shippuden tem dados fora das seções no
modelo: o leitor pula para a próxima seção `0xCCCC`.

**Montar com o jogo aberto.** O `gravar-sessao.bat` põe em `PS2_LAB` a linha do `laboratorio.py`; o
painel roda essa linha em segundo plano (saída em `mods\laboratorio.log`) e, no fim, pede ao motor
para reler a pasta de mods (`ps2::mods::recarregar`). Arquivo mudado ganha uma cópia nova numa área
depois do fim do disco; arquivo que saiu devolve ao jogo o dele. O jogo pega na próxima vez que
carrega o personagem (volta para a seleção). O `laboratorio.py` só remonta quem mudou
(`laboratorio.feito`: uma linha por personagem), guarda os arquivos lidos da ISO em
`mods\guardado\laboratorio\iso` e, para personagem portado, monta sempre sobre a cópia original em
`mods\guardado\laboratorio`. Quem sai da receita volta ao original.

**Área extra depois do disco.** As áreas do Master Mode encheram com 20 golpes em dois personagens. O
motor aumenta o `DATA.CVM` em 256 MB ao abrir (o jogo pega o tamanho uma vez só e não lê além dele) e
serve ali o que não cabe e as cópias recarregadas.

**Voltar ao original.** Põe os valores do `golpes-<cod>.patch` de volta (de outro `.patch` dos mods, do
executável ou do `.lutador`), renomeia o arquivo para `.off` e tira o personagem da receita.

**Habilidades.** Jutsu 1 e 2 (`jutsus.txt`), especial (`especial-<cod>.patch`, os campos de
`habilidades.ps1`) e item do L2 (`itens.txt`), para qualquer personagem. O motor relê os dois `.txt`
e os `.patch` (inclusive os novos da pasta de mods) no quadro seguinte; uma escolha feita na tela
Customize Jutsu do jogo continua valendo mais.

**Pendente.** O Iruka com o trás + ○ do Shikamaru clássico faz o movimento, mas não lança o
papel-bomba. O golpe do Shikamaru tem `0xFFF5` no lugar dos quadros de acerto; o código do Iruka (que
veio do Kakashi) parece não tratar essa marca. O pra frente + ○ do Iruka lança: seguir esse caminho.

## O painel (como encaixa no motor)

O motor usa SDL2 (janela, teclado, controle; as teclas F8/F9/F11 já são tratadas em `host/window.cpp`) e
WebGPU para desenhar. A Dear ImGui (MIT) tem suporte pronto para os dois: o painel desenha por cima da
imagem do jogo e, aberto, fica com o mouse/teclado/controle sem o jogo receber junto. Fechado, não custa nada.

## Nomes dos golpes

Tabela em `0x902D90` (arquivo de texto do jogo, `TEXTENG`), uma entrada por personagem.
Cada entrada aponta para uma lista de nomes **na mesma ordem dos comandos**; nome vazio = golpe sem
nome próprio. Os outros idiomas têm a mesma tabela nos seus arquivos de texto.

## A conferir no jogo

- [x] Direções das finalizações e dos combos curtos (conferido pela tela de comandos).
- [x] O "para trás" perto do oponente é o agarrão (no chão e no ar).
- [ ] Comandos 4 a 9, 10 a 18, 19 e 20: o que são. Suspeita (01/12): 4 a 9 são do chakra
      (segurar baixo carrega a barra; segurar cima é a provocação; o △ não entra nisso). No Kakashi a provocação fala
      uma frase e liga o Mangekyo Sharingan (comando 21, sem botão próprio), que dá outra habilidade.

## O que falta mapear antes de construir

1. **O golpe por dentro** (registro de 0x4C bytes): animação, dano, para onde joga, tempo, custo de
   chakra. É o que a pessoa mais vai querer mexer. Primeiro leio pela ficha, depois confirmamos no
   jogo mudando um campo por vez.
2. **As caixas de acerto e do corpo**: onde ficam (no golpe ou na animação) e como desenhar.
3. **As animações de cada personagem**: a lista de nomes da ficha e o que existe no arquivo do modelo;
   decide o que dá para trocar dentro do personagem.
4. **Jutsus, ultimate, provocação e despertar**: registros do ultimate (`0x920610`), buffs, o que liga o
   modo despertado.
5. **O lutador vivo no modo treino**: onde fica na memória e quando o jogo copia a ficha para ele
   (decide o que muda na hora e o que precisa reiniciar o round).
6. **Os controles no motor**: como o painel pega mouse, teclado e controle sem o jogo receber junto.

## Fora da fase 1 (anotado para depois)

- Desligar o ajudante também no modo batalha.
- Painel só no modo treino.
- Cor da aura dos buffs.
- Completar os combos de personagem portado a partir do modelo (o Tobi tem 42 comandos; o Kakashi, 48).
- Editor de animação quadro a quadro com a bola de acerto (testar antes o importador de CCS para Blender).
- Visual e roupa.

## Bola de acerto ao vivo (03/12, fotos do teste 5b)

Rajada de fotos de 10 em 10 quadros com o Kakashi socando o Naruto no treino. Conferido: no quadro
do acerto, a bola que o jogo calcula fica exatamente no osso do golpe (só x e altura).

| Onde | O que é |
|---|---|
| `0x61989C` | ponteiro da câmera (`0xB3ECA0`, o mesmo em todas as sessões) |
| câmera `+0x40` | matriz mundo → tela (ponto em linha × matriz, divide por w; tela do GS, centro 2048) |
| câmera `+0x200` / `+0x210` | cantos da imagem: 1792,1824 e 2304,2272 (512 × 448) |
| câmera `+0x274` | campo de visão (1.0 = 4:3, 0.75 = 16:9; já usado pelo modo 16:9) |
| lutador `+0x30/+0x34/+0x38` | posição (x, profundidade, altura) |
| lutador `+0x48` | para onde olha (+π/2 direita, −π/2 esquerda) |
| lutador `+0x8C` | id do personagem; `+0x90..+0xCC` = cópia da ficha (+0xC8 golpes da ficha, +0xCC golpes vivos) |
| lutador `+0x1C0` | quadro atual (short). É por ele que o acerto liga (o `+0x1EC` anda na velocidade do golpe) |
| lutador `+0xB84` / `+0xB8C` | animações prontas (+0x00 → nome, +0x0C quantos quadros) / animação atual |
| lutador `+0xA4C` | comando atual (cópia viva) |
| lutador `+0xA50` | bloco de acerto do golpe atual = golpe + 0x1C (segundo bloco 0x18 depois). No fim da sequência aponta para o golpe 0x0000FFFF |
| lutador `+0xC98` / `+0xCA0` | raio e lugar da bola que o jogo calculou (profundidade = 0) |
| lutador `+0xE6C` | modelo: `+0x98` lista de ossos, `+0x9C` quantos; osso `+0x00` matriz no mundo (posição em +0x30), `+0x80` osso pai, `+0x90` → nome |

Bloco de acerto: `+0x00` tipo (0x12 ataque, 0x28 sem acerto), `+0x04` quadros (início | fim<<16;
0x8001 = sem acerto, 0xFFFF/0xFFFF = todos), `+0x08` raio, `+0x0C` → nome do osso ("" = corpo),
`+0x10/+0x14` deslocamento (frente, altura). O golpe `+0x00` (parte baixa) é a animação que ele toca
e `+0x06` a velocidade (0x100 = 1.0).

O choque é no plano x/altura: a profundidade não conta. Os nomes de osso que os golpes usam são textos
fixos do executável (`0x41C320` "l foot", `0x41C340` "l forearm", `0x41C380` "r finger0"...).

No painel: seção "Golpe ao vivo" e tecla F2 (bola por cima da luta, painel aberto ou fechado).

## Mapa do NarutimateModding (04/12)

Os nomes dos campos do comando, do golpe, da ficha, do despertar e do gerente da luta foram revisados com o
conhecimento publicado por Matheus Silva (zMath3usMSF). Resumo completo, com créditos e o que já conferimos:
[ESTUDO-NARUTIMATE.md](ESTUDO-NARUTIMATE.md). Sem código copiado.

Pontos novos no painel (04/12):
- **Propriedades deste golpe** (árvore): vem depois de (`+0x18`), agarrão (`+0x11`), dano, recuo, chakra,
  acertos, parada, alcance, efeitos, sons.
- **Segura no agarrão** (ficha `+0x18`). O Tobi aponta para `OBJ_eff_dummy_tobhol0`, que não existe no modelo dele.
- **Despertar**: aura (0–16), cor do corpo, bônus.
- **Recomeçar a luta** (cena = 0x18, só no treino).
- Bola de acerto: arrastar com o mouse muda o deslocamento (frente/cima); soltar numa junta troca o osso.

## Descobertas de 05/12 (agarrão e despertar do Tobi)

- **Lista de animações (ficha +0x44/+0x48):** as posições 70 a 77 são do jutsu e do especial (cha/chb). O jogo
  só põe ali animações do arquivo do jutsu escolhido, então não servem para golpes novos. As vazias do meio o
  jogo usa por número. A lista pronta fica no objeto do lutador (+0xEE0 até +0x1154): **cabem 157**. A
  ferramenta agora faz a lista crescer no fim.
- **Lutadores portados (`mods\*.lutador`):** os dados são gravados no primeiro quadro, depois das linhas 0 dos
  patches. Antes de 05/12 as mudanças do painel na ficha deles se perdiam a cada sessão. Agora o motor
  reaplica essas linhas.
- **Código próprio de cada personagem:** ficha +0x1C aponta para 8 funções. As do Kakashi clássico tratam
  certos comandos por número (0x2D1460 e 0x2D1CF0 conferem 4, 5, 6, 0x17, 0x19–0x1D, 0x20–0x22 e 0x24). No
  agarrão que pegou (nº 36), ele **salta por cima do adversário e vira** em quadros fixos, e muda a reação de
  quem apanha (0x2C). Um golpe copiado leva animação e acerto, mas **não esse código**: o Tobi agarra e
  empurra para a frente.
- **Segura no agarrão (ficha +0x18):** precisa ser o objeto que a animação do agarrão move
  (OBJ_eff_dummy_xxxhol0). Na mão, o adversário segue o braço.
- **Despertar:** o lutador conta as tentativas (+0x514/+0x594) e marca "despertado" em +0x534 e +0x8C4, com
  o efeito em +0x8C8. No Tobi da custom a marca nunca liga. Suspeita: as funções próprias dele (ficha +0x1C:
  só [1] e [2]) ou as posições 35 a 40 da lista de animações.
- **Desempenho:** a linha `[ritmo]` do log mede o tempo entre quadros. Os engasgos vêm da entrega da imagem
  (`gs_tela` na linha `[perf]`) nos cenários pesados, não dos mods (0,5 ms por quadro).
