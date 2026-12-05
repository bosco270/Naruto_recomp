# Estudo: o que o NarutimateModding já descobriu (04/12)

Este documento resume, **com as nossas palavras**, o que aprendemos lendo os projetos públicos de
**Matheus Silva (zMath3usMSF / NarutimateModding)** — <https://github.com/zMath3usMSF>.

- Os repositórios dele **não têm licença** (todos os direitos reservados). Por isso **não copiamos
  código nenhum**: só usamos o *conhecimento* (endereços, significado de campos), conferimos tudo no
  nosso motor e escrevemos o nosso próprio código.
- Onde a informação veio dele, está marcado **[NM]**. Onde nós conferimos no nosso motor/fotos,
  está marcado **[conferido]**. O que ainda não foi testado fica **[a conferir]**.
- Os endereços são do **UN5 PAL** dentro da memória do PS2 (o que o nosso motor usa). As ferramentas dele
  leem a memória do PCSX2, que soma `0x20000000` a esses endereços.

## Projetos dele (o que cada um faz)

| Projeto | Para que serve |
| --- | --- |
| UN5ModdingWorkshop | Editor ao vivo (PCSX2): parâmetros gerais, golpes/combos, jutsus, despertar, seleção, CCS, VRAM |
| UN5CharPrmEditor | Versão mais antiga do mesmo editor de personagem |
| UN5EventEditor / UN5EventScriptEditor | Eventos e roteiros do modo história |
| UN5ADVCONSTEditor | Constantes do modo aventura |
| UNH3MovieScriptEditor | Roteiros de cena do Ultimate Hero 3 |
| NUCModelConverter | Conversão de modelos entre jogos da série |

## Tabela de personagens

- `0x5AC8C0 + 8 × id` → `+4` aponta para a **ficha** do personagem. **[NM] [conferido]**
- No UN6 a tabela fica em `0x956100`. **[NM]**

## A ficha (cabeçalho)

| Campo | O que é |
| --- | --- |
| `+0x14` | nome do modelo (`MDL_...`) |
| `+0x18` | **objeto que segura o adversário no agarrão** (`OBJ_eff_dummy_xxxhol0`) **[NM]** |
| `+0x1C` | 8 funções do moveset (código do jogo) **[NM]** |
| `+0x2C` | lista de comandos (0x54 cada) **[conferido]** |
| `+0x3C` | lista de golpes (0x4C cada) **[conferido]** |
| `+0x48` | nomes das animações (slots) **[conferido]** |
| `+0x58…` | parâmetros gerais: altura, largura, velocidade, pulos, dash, força… **[NM]** |

## Comando (0x54 bytes) — a "entrada" de um golpe na lista de combos

| Offset | Campo | Notas |
| --- | --- | --- |
| `+0x08` | índice (u16) | |
| `+0x0A` / `+0x0C` | índice na tabela de nomes do combo | **não** é "dono do código" (hipótese nossa derrubada) |
| `+0x0E` | índice do jutsu | |
| `+0x10` | flag especial | |
| `+0x11` | **agarrão**: 1 = tentativa, 2 = pegou | **[NM]** |
| `+0x12` / `+0x13` | jutsu / jan-ken-pon | |
| `+0x14` | direção, chão/ar | |
| `+0x16` | defesa | |
| `+0x18` | **vem depois de** (comando anterior) | **[NM] [conferido]** |
| `+0x19` | passo na sequência | |
| `+0x1A` | dificuldade do kawarimi | |
| `+0x1C` | tipo (bit1 chão, bit2 ar) | o jogo muda isso em memória |
| `+0x1D` / `+0x1E` | direcional / botão | |
| `+0x1F` | executa sozinho | |
| `+0x20` / `+0x24` / `+0x28` | chakra / dano / recuo | float |
| `+0x2C` / `+0x2D` | efeito no dano / na defesa | u8 |
| `+0x2E` / `+0x30` / `+0x32` | acertos / parada (hitstop) / velocidade do acerto | |
| `+0x34` / `+0x38` | alcance 1 / 2 | |
| `+0x3C` | direção do recuo | |
| `+0x40…+0x4E` | sons e partículas (errou, jogador, atraso, acerto, dano, defesa, inimigo) | |
| `+0x50` | primeiro golpe deste comando | **[conferido]** |

Índices fixos: 0–3 jutsus, 4–9 ultimates, 10–18 golpes extras, 19 dash, 20 jan-ken-pon. **[NM]**

## Golpe ("Animation", 0x4C bytes)

| Offset | Campo |
| --- | --- |
| `+0x00` | slot da animação |
| `+0x02` / `+0x04` / `+0x06` | duração / quadro inicial / velocidade (256 = 1×) |
| `+0x0A` | quadro em que o personagem se move |
| `+0x0C` / `+0x10` | distância X / Y |
| `+0x14` / `+0x18` | deslize |
| `+0x1C…+0x30` | **bloco de acerto 1**: tipo, quadros, raio, osso, deslocamento para a frente / para cima |
| `+0x34…+0x48` | bloco de acerto 2 (mesmo formato) |

Tudo isso bate com a bola de acerto que medimos ao vivo (03/12). **[conferido]**

## Despertar (awakening)

- `0x5C91B0 + 8 × id`: o despertar do personagem (um ID, ou ponteiro para lista se tiver mais de um). **[NM] [conferido: Kakashi = 73]**
- Registros em `0x5A8260 + 0x64 × n`:
  `+0x0C` duração, `+0x10` chakra infinito, `+0x14` dano, `+0x18` defesa, `+0x1C` velocidade,
  `+0x20` pulo, `+0x5C` cor do corpo, `+0x60` **aura (0 a 16)**. **[NM] [conferido: Kakashi aura 6]**
- UN6: `0x962170` e `0x94A000`. **[NM]**
- Vários personagens podem dividir o mesmo registro — o painel avisa "também usado por".

## Gerente da luta

- `[0x617EF0 − 0x1F0]` = gerente. `+0x0C` modo (3 = treino), `+0x4C`/`+0x74` id P1/P2,
  `+0x50`/`+0x78` próximos ids, `+0xDE4`/`+0xDE8` objetos P1/P2. **[NM] [conferido em fotos]**
- `[0x617EF0 − 0x1D0]` = cena (0xF = luta). Escrever `0x18` **recomeça a luta**. **[NM]** (nosso botão "Recomeçar a luta")

## Jutsus (configuração)

- Tabela de 197 entradas em `0x8C8910` (contagem + ponteiro), blocos de 0x44 com flags de câmera etc. **[NM] [a conferir]**

## O que isso mudou no nosso projeto

- Os campos do painel agora têm nomes certos ("Propriedades deste golpe").
- "Vem depois de" e "Agarrão" usam `+0x18` e `+0x11`.
- "Segura no agarrão" usa a ficha `+0x18`. Descoberta nossa a partir disso: **o Tobi da custom aponta para
  `OBJ_eff_dummy_tobhol0`, que não existe no arquivo do modelo dele** — forte suspeito do agarrão travado.
- Aba Despertar: cor da aura, cor do corpo e bônus.
