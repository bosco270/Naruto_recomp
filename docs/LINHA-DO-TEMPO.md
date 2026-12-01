# Linha do tempo UN3 → UN4 → UN5 (formato da ficha de lutador)

Estudo comparando os executáveis PAL dos três jogos (`SLES_552.37`, `SLES_554.81`, `SLES_556.05`),
personagem por personagem, pelo mesmo número. Nenhum dado do jogo aqui: só o formato e as regras.

## Onde fica a ficha

| Jogo | Tabela de lutadores | Ficha | Exemplo |
|---|---|---|---|
| UN3 | `0x484730` | 0xE0 bytes | Kakashi clássico (8) em `0x3B5060` |
| UN4 | (a achar; as fichas são achadas pelo nome `2xxxbod1.ccs` em `+08`) | 0xE0 bytes | Naruto Shippuden (57) em `0x521DE0`, Kakashi Shippuden (70) em `0x55BA30` |
| UN5 | `0x5AC8C0` | 0xE0 bytes | Kakashi Shippuden (70) em `0x5325C0` |

Os números de personagem são os mesmos nos três (1 Naruto, 57 Naruto Shippuden, 70 Kakashi
Shippuden...). O 8 (Kakashi clássico) existe só no UN3.

## O que mudou em cada passo

**UN3 → UN4** (a mudança grande):
- todo personagem ganhou **1 comando** (posição 20, entrada `0x04000000`) e **7 golpes** num bloco;
- índices de tabelas gerais do motor andaram: palavra 14 alta +1, palavra 13 alta +1 (a partir de
  `0x4B`), palavra 7 byte 0 +1 (a partir de `0x14`);
- cabeçalho do comando: as bandeiras passaram ao formato do UN5 (o Kakashi Shippuden já tem `0x8C`).

**UN4 → UN5** (ajuste de formato):
- comandos encolheram de 0x64 para 0x54 bytes: 7 nomes (um por idioma) viraram 2 nomes e um
  cabeçalho de 2 palavras (`(0x8000|id)<<16 | índice` e `bandeiras<<16 | id`);
- mais índices de tabelas gerais: palavra 7 byte 0 +2 (a partir de 6); palavra 14 baixa
  6..0xA +1, 0xB.. +5, 0x18.. +6;
- quantidade de comandos, golpes e animações: **igual** em quase todos os 64 personagens que
  existem nos dois; os golpes batem campo a campo em ~80% (o resto é balanceamento e velocidade).

## Consequência para portar

- Um personagem do **UN4** está a um passo do UN5: compactar os comandos e aplicar as regras
  UN4 → UN5. Nada de comando ou golpes faltando.
- Do **UN3** são dois passos (as regras do `portar_lutador.py` juntam os dois) e ainda faltam o
  comando e os 7 golpes que o UN4 acrescentou.
- O catálogo de ultimates do UN5 fica no `strmcmn.ccs` (blocos `SINF` e `SSTR`); falta comparar
  com o do UN4 (está no `DATAE.CVM` do UN4, que tem 530 MB).
