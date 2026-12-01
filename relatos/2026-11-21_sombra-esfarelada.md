# "Farinha preta" em volta dos personagens

- **Data:** 21/11/2026
- **Onde:** qualquer luta; mais visível no modo treinamento (Kakashi)
- **Print:** `relatos/prints/sombra_nos_personagens.png`

## O que se vê

Uma mancha escura, granulada e quadriculada, que acompanha o personagem, principalmente ao lado das costas e das pernas. Parece "farinha preta" ou "esfarelado". O cenário inteiro também mostra uma trama quadriculada fina.

## Hipóteses

1. **Efeito que lê a própria tela como textura** (silhueta ou sombra suave). O PS2 faz isso em resolução nativa. Na escala 2×, as amostras caem fora do lugar e o efeito esfarela. É a mais provável.
2. **Pontilhado (dithering) do PS2** reproduzido na escala errada. Explicaria a trama fina no cenário todo.
3. Programa VU1 de sombra (entrada `0848`, mistura subtrativa) desenhando com dados errados. Menos provável depois da correção do `XGKICK`.

## Próximo teste

`motor-un5\gravar-sessao-escala1.bat` (resolução 1×), mesma cena no modo treinamento:

- a farinha some → o defeito vem da escala (hipóteses 1 ou 2);
- continua igual → olhar o programa de sombra e as misturas de cor.

## 21/11 03:05: teste em 1×

- Em 1× a farinha ficou **pior**, não melhor: a escala não é a causa. Hipótese 1 (efeito desalinhado pela escala) descartada na forma original.
- O pontilhado (`DTHE`) é ligado pelo jogo, mas o motor não o aplica: hipótese 2 descartada.
- Bom sinal no log: as escritas no registrador fantasma `0x6E` (mais de 100 mil por sessão antes do `XGKICK` temporizado) zeraram.
- Nova hipótese: o motor emula a memória de vídeo inteira na GPU e desenha em lotes paralelos. Um efeito que lê a tela enquanto escreve nela (silhueta/desfoque/sombra) pode virar ruído pontilhado se a ordem de leitura e escrita não for respeitada dentro do lote.

## Próximo teste

`motor-un5\gravar-sessao-referencia.bat`: renderizador de referência por software (`PS2_GS=cpu`, fiel ao PS2 e lento). No treinamento, olhar o personagem parado:

- a farinha some → defeito no desenho pela GPU (ordem leitura/escrita nos lotes);
- continua → olhar os dados que o jogo manda (programa VU1 de sombra, misturas).

## 21/11 03:15: causa provável e correção

- No renderizador de referência a farinha **continua**. Então ela não vem do desenho paralelo na GPU: vem do que o jogo manda e de como a imagem final é montada.
- Causa provável: o **filtro antitremulação do PS2** não era reproduzido. Nas lutas, `PMODE 0x7F67` liga os dois circuitos de saída lendo a mesma imagem com uma linha de diferença (`DISPLAY1` DY 73, `DISPLAY2` DY 72) e os mistura a 50% (`ALP 0x7F`). O jogo desenha a sombra com padrão quadriculado e conta com essa mistura para alisá-la. O motor mostrava um circuito só, e o quadriculado aparecia cru. Isso também explica a trama fina no cenário e a piora em 1×.
- **Correção** (`gs.cpp` `line_mix()`, `gpu.cpp`, shader `display` em `gs.wgsl`): cada linha da saída mistura a linha vizinha com o peso do `ALP`, na GPU e no software. Verificado aqui: os dois `.cpp` compilam e o shader passa na validação do naga. Falta o teste em jogo.
- Para comparar: `set "PS2_NO_LINE_MIX=1"` desliga a mistura.

## 21/11 03:20: mistura de linhas não resolveu

- Motor montado às 03:15 com a mistura de linhas e rodou sem erro. A imagem ficou mais suave na vertical, mas a farinha **continua**.
- Print: `relatos/prints/farinha_preta_apos_mistura_de_linhas.png`. Agora dá para ver melhor: são **riscos escuros e granulados na diagonal**, atrás e em volta dos personagens (bem visíveis no Rock Lee, entre as pernas do Kakashi). Parece a **sombra projetada no chão** saindo esfarelada em vez de lisa.
- Descartados até aqui: escala, pontilhado do PS2, desenho paralelo na GPU (o software mostra igual) e o filtro antitremulação sozinho. A mistura de linhas fica ligada, porque é o comportamento real do PS2; `PS2_NO_LINE_MIX=1` desliga.

## Próximo passo

Usar o registro de desenhos do motor (`PS2_CAPTURE=quadro,pasta,quantidade`). Ele grava cada desenho de um quadro (`draws.tsv`: formato, textura, mistura, teste) e as imagens intermediárias. Com isso, achar o desenho da sombra e ver se o problema está na textura dela (formato, filtro, alfa) ou na mistura com o chão.

## 22/11 13:25: arredondamento do VU1 não resolveu

- `gravar-sessao-arredondamento.bat` (`PS2_VU_ROUND=zero`). O log confirma `[vu1] rounding toward zero`, mas a farinha continua igual (`relatos/prints/sessao_arredondamento.png`). Fica como opção, desligada por padrão.
- Conferido no log: a mistura de linhas está ativa (`PMODE 0x7F67`, `DISPFB1`=`DISPFB2`=`0x1070`, `DISPLAY` DY `0x49`/`0x48`).
- Ampliando, a farinha é um **quadriculado escuro** no chão em volta dos personagens, com período maior que uma linha (por isso a mistura de linhas não o apaga).

## Próximo passo: captura de um quadro

`motor-un5\gravar-sessao-captura.bat`: `PS2_CAPTURE=4700,relatos\captura,2` + `PS2_CAPTURE_TEXTURES=1`. Grava cada desenho dos quadros 4700 e 4701 (`draws.tsv`), cada área de desenho ao ser trocada (as etapas da sombra: cópia do Z, volumes no canal R e cena) e as texturas usadas. Pelo estudo do HiddenLeaf, a sombra usa a cópia do Z em FBP `0x1E0` (Z24) e os volumes em `0x1C0`.

## 22/11 13:50: captura de um quadro: a farinha nasce no teste de profundidade da sombra

Referência do jeito certo (enviada pelo dono): `relatos/prints/minha_contribuicao.png`, mesmo treino, sem farinha.

Captura `relatos/captura/` (quadros 4700–4701, `draws.tsv` + imagens das etapas):

1. **d62:** cópia da profundidade da cena (`TEX 1E00` = página `0xF0`, Z24, 512×512) para `FBP 0x1E0` (Z24 como cor), reduzida a 256×256 (imagem `000064`).
2. **d63:** limpa `FBP 0x1C0` (CT32, 256 de largura).
3. **d64 em diante:** volumes de sombra em `0x1C0`, `FBMSK FF000000`, `ZBUF 0x1E0` Z24 sem escrita, `TEST 0x70000` (`ZTE`=1, `ZTST`=GREATER), alternando `ALPHA 0x48` (soma) e `ALPHA 0x42` (subtrai): *stencil shadow* em cor.
4. **d608:** sprite de tela inteira aplica `0x1C0` como textura `CT24` sobre a cena (`ALPHA 0x44`).

Na área das sombras (`000065`) ficam **1.220 pontos soltos** de valor 1 a 5 na região da sombra de cada personagem, em vez de uma **mancha sólida**. Cada ponto vira sombra cheia na aplicação: **é a farinha**.

- A mistura `((A−B)×C>>7)+D` com arredondamento para baixo está correta nos dois renderizadores. A cobertura de arestas compartilhadas também é consistente.
- **Causa provável:** precisão da profundidade. A face de trás do volume encosta no chão, então o teste GREATER compara valores quase iguais. O PS2 interpola Z exato, em ponto fixo. O motor usa pesos `float` (24 bits de mantissa) para Z de 24 bits, com erro de ±1–2 unidades, e o teste vira aleatório pixel a pixel.

**Correção (renderizador de software, `raster.cpp`):** cobertura por funções de aresta em inteiros de 64 bits nas unidades de 1/16 de pixel, e Z interpolado em `double` a partir delas. Teste: `gravar-sessao-referencia.bat` (lento). Se a farinha sumir, levar o Z exato para o shader da GPU (sem `f64`/`i64` no WGSL: usar aritmética de precisão dupla com dois `f32` ou planos relativos).

## 22/11 13:55: precisão do Z também descartada

- `gravar-sessao-referencia.bat` com o `raster.cpp` exato (montado às 13:41, log `presenting through SDL`): a farinha continua. A precisão do Z **não** é a causa. A correção fica (é mais fiel), mas não resolve.
- Próxima suspeita: a ordem soma/subtração com `COLCLAMP`. Com a conta "dando a volta" (`COLCLAMP`=0), a ordem não importa. Com trava em 0 (`COLCLAMP`=1), subtrair antes de somar deixa +1. O motor implementa o registrador certo, e o jogo o escreve 1.785 vezes por sessão, mas o valor nos desenhos da sombra ainda é desconhecido.
- **Captura detalhada** (`gravar-sessao-captura-sombra.bat`): 1 quadro, a página `0x1C0` salva depois de **cada** desenho (`PS2_CAPTURE_EVERY=1`, `PS2_CAPTURE_EVERY_FBP=1C0`), e uma linha `state` por desenho com `COLCLAMP`, `PABE`, `TEXA`, `DTHE`, `FBA`, `XYOFFSET`, faixa de Z e cor do 1º vértice.

## 22/11 14:30: captura desenho a desenho (826 imagens da página 0x1C0)

Como o jogo faz a sombra (conferido imagem a imagem):

1. **d66:** "limpa" `0x1C0` com **(128,128,128)**, a base da contagem.
2. **Volumes:** cor `80000001` (R=1, A=0x80), `ALPHA 0x48` soma 1 e `0x42` subtrai 1, `TEST` GREATER contra a cópia do Z em `0x1E0`, `COLCLAMP`=1. A base de 128 faz a ordem soma/subtração não importar.
3. **d886:** subtrai 128 da tela inteira: sobra a contagem acima de 128, que é a sombra.
4. A aplicação na cena usa essa contagem.

O que está errado: depois dos volumes (imagem `000800`, ainda com base 128) há ~950 pixels em 129 e **~920 em 127**, misturados **dentro da silhueta dos personagens**. Num volume fechado, cada raio entra e sai uma vez e a contagem só pode ser 0 ou +1: **−1 é impossível**. Logo, as faces de entrada e de saída **não cobrem os mesmos pixels**: os triângulos dos volumes chegam inconsistentes. Possíveis causas: classificação frente/costas feita pelo código do jogo (traduzido) diferente da do PS2, ou vértices que deveriam coincidir chegando ligeiramente diferentes.

Descartados nesta captura: base da contagem (128 correta), `COLCLAMP` (base 128 evita a trava), escrita da cópia de Z (embaralhamento Z24 correto), amostragem da cópia (texel par, como o PS2), bit `ADC` (tratado).

Próximo passo: `PS2_CAPTURE_VERTICES=1C0` registra os vértices de cada triângulo dos volumes. Com eles, refazer os volumes fora do jogo, com conta exata, e verificar se a geometria fecha (entrada × saída) e se a classificação está certa.

## 22/11 14:45 — causa encontrada

Comparei a captura F9 draw por draw (os triângulos do volume capturados + a cópia de Z) com uma simulação exata. A primeira divergência aparece já no 2º draw de volume: pixels no **meio** do triângulo, com margem de Z enorme (~35.000 unidades), simplesmente não recebiam o +1/−1. Ou seja, não era Z nem cobertura.

Causa: a cor do volume (1) e o alpha (128) eram interpolados com pesos em float que, em alguns pixels, somam 0,99999. A conversão para inteiro truncava: cor 1 → 0 ou alpha 128 → 127, e `(1·127)>>7 = 0`. O pixel perdia a contagem e virava um grão preto (ou claro). Simulando exatamente esse comportamento, a imagem do motor é reproduzida: de 2197 pixels diferentes para 44.

Correção: um pequeno viés (1/256) antes de converter cor, alpha e névoa para inteiro, nos dois caminhos:
- `runtime/src/gs/raster.cpp` (`plot`, software);
- `runtime/src/gs/gpu/gs.wgsl` (`shade`, GPU — o caminho padrão).

Próximo passo: recompilar com `construir.bat` e conferir no modo treino com `gravar-sessao.bat`.

## 22/11 14:50 — RESOLVIDO

Testado no jogo depois do `construir.bat`: a farinha preta sumiu. Registrado como marco no painel.

O que levou à solução, para a próxima vez: hipóteses no escuro não andaram; o que resolveu foi capturar um quadro inteiro (F9, `PS2_CAPTURE_VERTICES`) e refazer a conta fora do jogo até a simulação bater com a imagem do motor, pixel a pixel.
