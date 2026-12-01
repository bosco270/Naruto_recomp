# Arquitetura

## Visão geral

O PS2 tem vários processadores. O port trata cada um de um jeito:

| Parte do PS2 | O que faz no jogo | Como roda aqui |
| --- | --- | --- |
| **EE** (Emotion Engine, MIPS R5900) | Lógica do jogo | **Recompilado**: cada função MIPS vira C++, compilado para x86-64 |
| **VU1** (unidade vetorial) | Transforma e ilumina os modelos 3D | Programas gravados durante o jogo e **compilados para C++**; os que ainda não foram gravados são interpretados |
| **IOP** (processador de E/S, MIPS R3000) | Som, leitura do disco, controle, memory card | Os módulos `.IRX` do disco são **interpretados**; as bibliotecas do kernel do IOP são **reimplementadas** (HLE) |
| **GS** (Graphics Synthesizer) | Desenha a imagem | Reimplementado em **WebGPU** (wgpu-native sobre Direct3D 12 ou Vulkan), com renderizador por software de reserva |
| **SPU2** | Mixa o áudio | Reimplementado, saída pelo SDL2 |

O código e o runtime vêm do [ps2-web-recomp](https://github.com/snuri00/ps2-web-recomp) (commit `d8a0a45`), com as alterações descritas abaixo.

## Componentes

```
NarutoLauncher.exe            Windows\src            confere a ISO e inicia o motor
    │  argumentos: SLES_556.05 --disc <iso> --pal --window --memcard ... --misses ...
    │  ambiente:   PS2_SCALE (1..3), opções PS2_* e um ambiente mínimo do Windows
    ▼
ps2run.exe                    motor-un5\build        host SDL2 + runtime do PS2 + código do jogo
    ├─ host\                  janela, entrada, áudio, apresentação
    ├─ runtime\               EE, IOP, SIF, GS, VIF, VU, IPU, SPU2, CDVD
    ├─ generated\unit_*.cpp   executável do jogo traduzido     (local, não publicar)
    ├─ generated\m_*.cpp      módulos carregados do disco       (local, não publicar)
    └─ generated\vu1_*.cpp    programas VU1 compilados          (local, não publicar)
```

### Launcher (`Windows\src`)

| Arquivo | Função |
| --- | --- |
| `core.cpp` | Leitor ISO9660 com limites de segurança, identificação do jogo, catálogo `engines.json` e plano de execução |
| `platform_win32.cpp` | Arquivos, SHA-256 via CNG, processo filho num *Job Object*, ambiente mínimo |
| `main_gui_win32.cpp` | Janela Win32 nativa |
| `cli.cpp` | `--inspect`, `--plan` e `--smoke-test` |

O catálogo (`Windows\build\Resources\engines.json`) liga um hash de ISO + executável a um motor compilado. Ele é gerado pelo `motor-un5\catalogo.ps1` ao fim de cada build. Se o hash do `ps2run.exe` não bater com o catálogo, o launcher recusa ("O motor do jogo foi alterado").

### Pipeline do motor

1. **Executável.** `SLES_556.05` é lido da ISO.
2. **Pontos de entrada.** O tradutor encontra a maior parte das funções sozinho. As chamadas por ponteiro que ele não enxerga ficam em `motor-un5\entries.txt`, por endereço ou como `MÓDULO:deslocamento`.
3. **Módulos do disco.** Durante o jogo, o UN5 carrega código extra em duas "janelas" de memória: `BTL_product.bin` em `0x006C6D00` (batalha) e `TextEng.bin` em `0x008F3D00`. As imagens desses módulos ficam em `motor-un5\dados-locais\`.
4. **Tradução.** O `eerecomp` gera `generated\unit_*.cpp` e `generated\m_*.cpp`.
5. **VU1.** O `vurecomp` transforma os programas gravados em `gravacao\vu1\` em `generated\vu1_*.cpp`.
6. **Compilação.** O clang (llvm-mingw) compila tudo junto com o runtime e gera o `ps2run.exe`.

## Correções feitas no ps2-web-recomp

O diff completo em relação ao commit `d8a0a45` fica no histórico do Git deste repositório.

### 1. Host para Windows
`host/window.cpp`, `runtime/src/gs/gpu/gpu.cpp`, `system.hpp`, `gpu.hpp`, `CMakeLists.txt`

O ps2-web-recomp só tinha janela nativa para Linux e macOS. Foram adicionados: a superfície WebGPU a partir de um `HWND` do Win32, as estatísticas de CPU e memória pela API do Windows e a ligação do wgpu-native com as bibliotecas de sistema do Windows. O runtime em si já compilava para Windows sem alterações.

### 2. RPC "manual" do IOP: `sceSifGetNextRequest` / `sceSifExecRequest`
`runtime/src/iop/sif.cpp`

**Sintoma:** o jogo parava no quadro 0, sem desenhar nada; o log mostrava `missing sifcmd #20`.
**Causa:** o módulo de som `SNDBASE.IRX` atende os pedidos do EE com um laço próprio: `GetNextRequest` → `ExecRequest` → `SleepThread`. O runtime só implementava o laço automático (`sceSifRpcLoop`).
**Correção:** as duas chamadas foram implementadas no mesmo modelo do laço existente. A thread da fila passou a ser acordada como no `iWakeupThread` do sifcmd real.

### 3. Módulos CodeWarrior `MWo3`
`recomp/main.cpp`

**Sintoma:** ao carregar o módulo de batalha, o jogo parava em `0x008EA080`, chamado pela rotina de construtores globais.
**Causa:** o cabeçalho `MWo3` do módulo traz os tamanhos de texto, dados e bss e a tabela de construtores. Os construtores ficam **na seção de dados**, que o tradutor não analisava.
**Correção:** a área analisável passou a incluir a seção de dados, quando a tabela de construtores aponta para ela. Os 9 construtores do `BTL_product.bin` e os 19 do executável principal (`0x5E7210–0x5E725C`) estão em `entries.txt`.

### 4. `close()` do `ioman` devolve o descritor
`runtime/src/iop/io.cpp`

**Sintoma:** tela preta ao entrar na luta, depois do "Now Loading 97%"; o log repetia `file close error!` centenas de milhares de vezes.
**Causa:** o `SNDBASE.IRX` faz `r = close(fd); if (r != fd) { espera; tenta de novo }`. O `ioman` do kernel do IOP devolve o próprio descritor num `close` bem-sucedido; o runtime devolvia `0`.
**Correção:** a biblioteca `ioman` (só ela, não a `iomanX`) passou a devolver o descritor.

### 5. `vurecomp` incremental
`recomp/vurecomp.cpp`

O `vurecomp` apagava e regravava todos os `vu1_*.cpp` a cada execução, o que forçava recompilação em todo build. Agora ele só regrava os arquivos cujo conteúdo mudou e remove os que deixaram de existir. Isso permite rodá-lo em todo `construir.bat`.

### 6. Temporização do `XGKICK` (GIF path 1)
`runtime/src/vu_micro.cpp`, `runtime/include/ps2/vu_ops.hpp`, `recomp/vurecomp.cpp`

No PS2, o `XGKICK` não copia o pacote na hora: o GIF lê a memória do VU1 aos poucos (cerca de um qword a cada 2 ciclos) enquanto o programa continua rodando. O programa VU1 de sombras e efeitos do UN5 (entrada `0x0848`) envia o pacote em `0x203` e só depois grava os dados dele em `0x205` e `0x206`. Copiado na hora, o pacote levava restos de vértices que o GS tratava como escritas em registradores: `SCANMSK` (tela listrada depois de um ultimate do Kankuro) e outros (quadros pretos).

Como funciona agora:
- O envio fica pendente, com o instante em que foi feito.
- Toda escrita na memória do VU1 informa o seu instante: `store_qword` no código traduzido, `store_q` no interpretador.
- O GIF lê o qword *k* do pacote no instante `t0 + 2·(k+1)`. Uma escrita que chega depois disso preserva, para o pacote, o valor antigo.
- O pacote sai no próximo `XGKICK` ou no fim do programa, **sempre na thread do VU1**. Uma primeira versão também enviava ao fim dos programas do VU0, que rodam na thread do EE, e isso gerava quadrados pretos aleatórios.

`PS2_XGKICK_IMMEDIATE=1` volta à cópia instantânea (`gravar-sessao-envio-antigo.bat`).

## Saída de vídeo

Nas lutas, o jogo programa o GS com `PMODE = 0x7F67`. Os dois circuitos de saída leem a mesma imagem (`DISPFB = 0x1070`), com uma linha de diferença (`DISPLAY1` começa na linha 73 da tela e `DISPLAY2` na 72), e são misturados a cerca de 50% (`ALP = 0x7F`). É o filtro antitremulação do PS2: cada linha da TV é a média de duas linhas vizinhas da imagem. O jogo conta com ele para alisar sombras desenhadas com padrão quadriculado.

Sem esse filtro, o quadriculado aparece cru, como uma "farinha preta" em volta dos personagens. Desde 21/11 o runtime reproduz a mistura (`line_mix()` em `gs.cpp` e o shader `display`), tanto na GPU quanto no renderizador por software. `PS2_NO_LINE_MIX=1` desliga a mistura para comparação.

## Ferramentas de diagnóstico

Variáveis de ambiente úteis em `ps2run.exe` (no `gravar-sessao.bat`, adicione `set "NOME=1"`):

| Variável | Efeito |
| --- | --- |
| `PS2_SCALE=1..3` | Resolução interna |
| `PS2_VU_RECORD=<pasta>` | Grava programas VU1 novos |
| `PS2_TRACE_DISPLAY=1` | Registra trocas de PMODE, DISPFB, DISPLAY e SCANMSK, escritas A+D em registradores inexistentes e pacotes do VU1 alterados pela temporização. É leve; `PS2_TRACE_TRX=1` registra também as transferências (pesado) |
| `PS2_GPU_LOW_POWER=1` | Pede a placa de vídeo de baixo consumo (em notebooks, a integrada). O launcher **não** usa |
| `PS2_NO_LINE_MIX=1` | Desliga o filtro antitremulação (mistura de linhas vizinhas), para comparação |
| `PS2_GS=cpu` | Renderizador de referência por software (fiel ao PS2, bem mais lento) |
| `PS2_XGKICK_IMMEDIATE=1` | Envio instantâneo dos pacotes do VU1 (comportamento antigo, para comparação) |
| `PS2_GPU_FALLBACK=1` | Usa o adaptador WebGPU de reserva, por software, para isolar problemas de driver |

O `ps2run.exe` também aceita `--frames N`, `--press QUADRO:BOTÃO`, `--frames-dir <pasta> --frame-every N` (capturas periódicas), `--save-state QUADRO:arquivo` e `--load-state arquivo`. Com `--load-state`, os quadros de `--press` contam a partir do quadro salvo.
