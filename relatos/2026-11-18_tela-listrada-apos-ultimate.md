# Tela listrada e misturada depois do ultimate jutsu

- **Data:** 2026-11-18
- **Como abriu o jogo:** launcher
- **Resolução:** 2×
- **Modo:** Free Battle
- **Personagens:** P1: Kankuro · P2: Hinata
- **Golpe ou momento:** ultimate jutsu (△ + ◯) que encerrou a luta; o defeito ficou na tela de resultados

## O que aconteceu

Depois do ultimate, a tela de resultados (Winner Kankuro, Health 90, Time 76, Bonus 545, Money 711) apareceu **em linhas alternadas** com um quadro antigo da luta. Uma linha mostra a tela nova; a outra, a imagem antiga, que não é mais atualizada. Antes, aconteceu o mesmo depois de um especial em Kakashi × Lee.

## O que era esperado

Tela de resultados limpa.

## Acontece sempre?

Duas vezes, as duas depois de um especial ou ultimate.

## Prints

- `prints/kankuro_x_hinata_bug_pos_ultimate.png`

## Análise

- Não há código faltando, e a barra de título mostra os VU1 a 101%: **não parece ser VU1**.
- O motor lê o framebuffer inteiro; se metade das linhas está velha, é o **framebuffer** que tem metade das linhas desatualizadas.
- Hipótese: renderização **por campo**. Em algumas cenas, o jogo desenha só as linhas pares ou só as ímpares, escolhendo pelo bit `FIELD` do registrador `CSR` do GS. Se, depois do ultimate, esse bit fica sempre com o mesmo valor quando o jogo o lê, o jogo desenha sempre a mesma metade, e a outra metade fica com a imagem antiga.
- Próximo passo: reproduzir com o `gravar-sessao.bat`, que agora registra `PMODE`, `SMODE2`, `DISPFB` e `DISPLAY` com o número do quadro e o campo (par ou ímpar).

## Rastreio (reprodução das 04:52)

- Os registradores de saída de vídeo **nunca mudam** depois do boot: `PMODE 0x7F67`, `SMODE2 0x1` e `DISPFB 0x1070` fixos. Hipótese do bit `FIELD` descartada.
- O registrador **`SCANMSK` (0x22)**, que impede o GS de desenhar as linhas pares ou as ímpares, só foi escrito nas **3 sessões com o bug** (2, 2 e 4 escritas). Nas outras 7 sessões, nenhuma escrita e nenhum bug.
- Conclusão provisória: o ultimate liga a máscara de linhas e algo a mantém ligada depois do efeito.

## Situação

Em investigação. O próximo teste registra os valores escritos no `SCANMSK` e cada reset do GS (`gravar-sessao.bat`) e compara com o `SCANMSK` desligado (`gravar-sessao-sem-scanmsk.bat`).

## Atualização 05:20: causa localizada

- Teste A/B: com `gravar-sessao.bat` a tela fica listrada. Com `gravar-sessao-sem-scanmsk.bat` não fica listrada, mas aparecem piscões pretos de um quadro.
- O valor gravado em `SCANMSK` é lixo (`0x8DB60001436B`). O jogo não pede a máscara de linhas.
- Em cada ultimate o motor escreve em dezenas de registradores do GS que não existem. A sessão com 2 ultimates tem exatamente o dobro dessas escritas da sessão com 1.
- O detector de A+D inválido (sessão 05:15, quadro 3487) aponta para o **VU1 (path 1)**. O cabeçalho GIF pede 2 escritas A+D, mas o primeiro bloco de dados é uma **cópia byte a byte do próprio cabeçalho** (`1122C00000008002`). O GS então recebe dados como se fossem endereços.
- Conclusão: ignorar `SCANMSK` só escondia um dos sintomas. O defeito está antes do GS: no programa VU1 que monta o pacote ou no carregamento VIF que preenche a memória do VU1.
- Próxima sessão: registrar o programa VU1 em execução (compilado ou interpretado), a memória ao redor do pacote, os carregamentos VIF em modo preenchimento (`WL > CL`) e a comparação `PS2_VU_CHECK` entre o VU1 compilado e o interpretador.

## Atualização 19/11 01:50: causa raiz e correção

Sessão `sessao-20261119-0142`, quadro 3382, programa VU1 de entrada `0848`. Trecho traduzido:

```
IADDIU vi1, vi0, 0x203
XGKICK vi1          ; manda o pacote em 0x203
SQ vf9,  0x205      ; e só então grava os dados dele
SQ vf11, 0x206
```

No PS2 real, o GIF lê a memória do VU1 aos poucos (cerca de 1 qword a cada 2 ciclos) enquanto o programa continua rodando, e o jogo conta com isso. O motor copiava o pacote no instante do `XGKICK`, então lia em `0x205`/`0x206` restos de vértices que o GS tratava como escritas em registradores (`SCANMSK` → listras; outros → quadros pretos).

O comparador `PS2_VU_CHECK` só acusou diferenças de flags entre o VU1 compilado e o interpretado, sem diferença de memória: a tradução está correta.

**Correção** (`runtime/src/vu_micro.cpp`): o `XGKICK` fica pendente até o próximo `XGKICK` ou o fim do programa. `PS2_XGKICK_IMMEDIATE=1` volta ao comportamento antigo para comparação.

## Atualização 19/11 02:45: primeira correção foi longe demais

- Teste das 02:22 (Kankuro × Tsunade no mapa noturno; Kakashi × Tenten de dia): o lixo do ultimate do Kankuro sumiu (zero escritas em `SCANMSK`, nenhum registrador inválido além do `0x6E`, que o GS real ignora). Mas apareceram **mais artefatos** que antes, e a sombra continua estranha.
- Motivo: adiar o envio até o fim do programa deixa entrar no pacote também as escritas **tardias**, aquelas que o jogo faz depois de o GIF já ter lido a posição, quando ele já está montando o próximo pacote no mesmo lugar.
- Nova versão: o envio fica pendente com o instante do `XGKICK`. Cada escrita na memória do VU1 informa seu instante (código traduzido: `store_qword`; interpretador: `store_q`). O GIF lê o qword *k* do pacote no instante `t0 + 2·(k+1)`; uma escrita que chega depois disso preserva o valor antigo para o pacote. O pacote sai no próximo `XGKICK` ou no fim do programa.
- Exige regenerar o código VU1: o `construir.bat` já faz isso nas etapas 3 e 5.

## Atualização 19/11 03:20: quadrados pretos explicados, envio antigo volta a ser o padrão

- Teste A/B (envio antigo × temporizado): o antigo é **muito melhor de jogar**. Nele, só um dos ultimates do Kankuro dá o bug; no temporizado aparecem quadrados pretos aleatórios.
- O diagnóstico mostrou que a temporização quase não muda o conteúdo dos pacotes (6 pacotes numa luta). O problema era de **thread**: o VU0 roda na thread do EE e passa pela mesma `run()`, e o envio pendente "no fim do programa" disparava também ao fim de cada programa do VU0. Isso mandava o pacote do VU1 da thread errada, no meio da execução dele.
- Corrigido: o envio pendente só sai na thread do VU1.
- **Padrão: envio instantâneo** (o comportamento testado). A temporização fica opcional com `PS2_XGKICK_TIMED=1`, pelo `gravar-sessao-envio-novo.bat`, até ser validada.

## 19/11 03:25: RESOLVIDO

Motor montado às 03:15 (temporização + correção de thread) e sessão das 03:16 pelo `gravar-sessao-envio-novo.bat`: sem o bug do ultimate do Kankuro, sem quadrados pretos, e "experiência muito melhor" que todas as anteriores. O diagnóstico registrou o próprio caso sendo corrigido: em `0x205`, o resto de vértice (`…8BA100009E93`) foi trocado pela cor `RGBAQ` que o jogo grava logo depois do envio.

A temporização passou a ser o **padrão**. `gravar-sessao-envio-antigo.bat` fica só para comparação. Detalhes técnicos: `docs/ARQUITETURA.md`, correção 6.
