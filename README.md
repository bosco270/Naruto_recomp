# Naruto Native Launcher — Ultimate Ninja 5 nativo no Windows

Port nativo para **Windows x64** de *Naruto Shippuden: Ultimate Ninja 5* (PS2, versão europeia PAL), feito por **recompilação estática**: o código do jogo é traduzido para C++, compilado para x86-64 e roda com um runtime que reproduz o hardware do PS2. Não é um emulador tradicional e não é uma reescrita do jogo.

> **English:** native Windows port of *Naruto Shippuden: Ultimate Ninja 5* (PS2, PAL) through static recompilation, built on [ps2-web-recomp](https://github.com/snuri00/ps2-web-recomp). You need your own disc image. No game code or data is included in this repository. Docs are in Portuguese; issues and pull requests in English are welcome.

**Você precisa da sua própria cópia do jogo.** Este repositório não contém, e nunca vai conter, código ou dados do jogo. Veja [LEGAL.md](LEGAL.md).

## Estado atual

| Área | Situação |
| --- | --- |
| Boot, menus, Mode Select | ✅ funciona |
| Free Battle (lutas completas) | ✅ funciona, testado com vários personagens e cenários |
| Controle (teclado e gamepad) | ✅ funciona |
| Save em memory card | ✅ funciona |
| Renderização na GPU (WebGPU sobre Direct3D 12/Vulkan) | ✅ funciona, resolução interna 1×, 2× ou 3× |
| Velocidade | 🟡 perto da velocidade cheia (50 campos/s PAL), com quedas pontuais |
| Gráficos | 🟡 pequenos defeitos visuais nos personagens; filtro antitremulação do PS2 não reproduzido |
| Master Mode (história) | ⚪ fora do foco |
| Kit de mods | 🟡 em andamento: personagens portados de uma custom (Iruka, Tobi), janela de habilidades e retratos da seleção |
| Estúdio de golpes (dentro do jogo) | 🟡 em andamento: painel F1 para mudar golpes, bola de acerto ao vivo (F2), pausa e quadro a quadro (F3/F4) |

Detalhes e bugs conhecidos: [docs/ESTADO.md](docs/ESTADO.md). Para onde o projeto vai: [docs/ROTEIRO.md](docs/ROTEIRO.md). Painel de acompanhamento: [docs/painel.html](docs/painel.html).

## Como jogar

Requisitos: Windows 10 ou 11 x64, placa de vídeo com Direct3D 12 ou Vulkan, cerca de 2 GB livres além da ISO e a ISO europeia **SLES-55605**, gerada da sua própria cópia.

1. Coloque a ISO em `dump_iso\`.
2. Dê dois cliques em `motor-un5\construir.bat`. Ele baixa as ferramentas de compilação para dentro da pasta, extrai da sua ISO o executável e os módulos de batalha, traduz o código do jogo para C++ e compila tudo. Num processador de 12 núcleos, o build completo leva poucos minutos; depois disso, só o que mudou é refeito. O log fica em `motor-un5\construir-log.txt`.
3. Abra `Windows\build\NarutoLauncher.exe`, selecione a ISO e clique em **Jogar**.


O launcher confere a ISO e o executável do jogo por SHA-256 antes de liberar o botão. Saves e logs ficam em `%APPDATA%\NarutoNativeLauncher\`.

**Controles do teclado:** setas = direcional · **Z** = ✕ · **X** = ◯ · **A** = ▢ · **S** = △ · **Q/W** = L1/R1 · **1/2** = L2/R2 · **Enter** = START · **Backspace** = SELECT · **F11** = tela cheia. Gamepads são reconhecidos automaticamente.

**Ferramentas dentro do jogo:** **F1** = ferramenta de golpes · **F2** = bola de acerto · **F3** = pausa · **F4** = anda um quadro com a luta pausada. Detalhes em [motor-un5/README.md](motor-un5/README.md).

> A primeira ISO validada pelo projeto tem um hash específico, registrado em `motor-un5\catalogo.ps1`. Uma ISO com o mesmo executável (`SLES_556.05`) mas hash diferente precisa ter o hash adicionado ao catálogo.

## Como funciona

```
ISO (sua) ──► SLES_556.05 (executável MIPS do PS2)
                   │  eerecomp: traduz o código MIPS para C++
                   ▼
              generated\*.cpp  (fica só no seu PC)
                   │  clang (llvm-mingw) + runtime do PS2 + SDL2 + wgpu
                   ▼
              ps2run.exe  ◄── NarutoLauncher.exe confere a ISO e inicia o jogo
```

Explicação completa, incluindo as correções que fizemos no runtime: [docs/ARQUITETURA.md](docs/ARQUITETURA.md).

## Estrutura do repositório

| Pasta | O que tem |
| --- | --- |
| `Windows\` | Launcher nativo Win32 (C++17): conferência da ISO, catálogo de motores, janela e linha de comando |
| `motor-un5\` | Motor do jogo: código do ps2-web-recomp com as nossas correções, scripts de build e gravação, lista de pontos de entrada |
| `kit-mods\` | Ferramentas de mods em Python: extrair o `DATA.CVM`, texturas, portar personagens, retratos da seleção |
| `docs\` | Arquitetura, estado do projeto, pesquisa técnica e privacidade |
| `scripts\` | Auditoria de privacidade e exportação do código-fonte para publicação |
| `tests\` | Testes do launcher com ISOs sintéticas (sem dados do jogo) |

## Como contribuir

O jeito mais simples de ajudar é jogar e reportar problemas com detalhes. Para quem programa, há trabalho em desempenho, gráficos, cobertura de golpes e no kit de mods. Veja [CONTRIBUTING.md](CONTRIBUTING.md).

## Créditos

- **[ps2-web-recomp](https://github.com/snuri00/ps2-web-recomp)**, de Samir Nuri (MIT): recompilador e runtime do PS2 em que o motor se baseia.
- **Naruto Native Launcher**, projeto original para macOS (MIT, "Naruto Native Launcher contributors"): conferência de ISO, catálogo de motores e as medições da [pesquisa técnica](docs/PESQUISA.md).
- **[NarutimateModding](https://github.com/zMath3usMSF)**, de Matheus Silva: mapas de campos dos golpes, combos, despertar e da luta usados como referência no estúdio de golpes ([estudo](docs/ESTUDO-NARUTIMATE.md); nenhum código copiado).
- **[Play!](https://github.com/jpd002/Play-)** (BSD 2-clause): tabelas do decodificador MPEG usadas pelo runtime.
- [SDL2](https://libsdl.org), [wgpu-native](https://github.com/gfx-rs/wgpu-native) e [llvm-mingw](https://github.com/mstorsjo/llvm-mingw).

## Licença e aviso legal

O código deste repositório é distribuído sob a [licença MIT](LICENSE). *Naruto* e *Ultimate Ninja* pertencem aos seus detentores. Este projeto não é afiliado nem endossado por Bandai Namco, CyberConnect2, Shueisha, Studio Pierrot, Sony ou Masashi Kishimoto. Leia [LEGAL.md](LEGAL.md) antes de publicar qualquer coisa.
