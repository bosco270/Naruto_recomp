# Como contribuir

Obrigado por ajudar! O projeto avança com dois tipos de contribuição: **gente jogando e reportando** e **gente programando**. As duas importam igualmente.

Antes de tudo, leia o [LEGAL.md](LEGAL.md). A regra principal é: **nada do jogo entra no repositório** (ISO, executável, C++ gerado, `ps2run.exe`, capturas, saves).

## 1. Montar o ambiente

Você só precisa do Windows 10/11 x64 e da sua ISO europeia (SLES-55605).

1. Clone o repositório e coloque a ISO em `dump_iso\`.
2. Rode `motor-un5\construir.bat`. Ele baixa as ferramentas para `motor-un5\ferramentas\` (llvm-mingw, CMake, Ninja, SDL2 e wgpu-native; ≈ 1,2 GB extraídos), compila o launcher e o tradutor, extrai da ISO o executável e os módulos de batalha, traduz o jogo para C++, compila os programas VU1 gravados e o motor, e atualiza o catálogo.
3. Abra `Windows\build\NarutoLauncher.exe`.


## 2. Jogar e reportar

Use `motor-un5\gravar-sessao.bat` em vez do launcher. Ele abre o jogo direto e grava em `motor-un5\gravacao\`:

- **`vu1\`**: programas das unidades vetoriais que apareceram. Cada programa novo, depois de compilado, deixa o jogo mais rápido.
- **`missing-code.txt`**: endereços de código que faltaram, se o jogo fechar sozinho.
- **`sessao-*.log`**: log da sessão.

A resolução interna da gravação é definida pela linha `set "PS2_SCALE=2"` no `.bat` (valores 1, 2 ou 3). No próximo `construir.bat`, os programas VU1 gravados são compilados automaticamente.

Ao abrir uma *issue*, inclua:

- **o que aconteceu** e **o que era esperado**;
- **modo, personagens, cenário e golpe** (por exemplo: "Free Battle, Kakashi × Lee, Vila da Folha, ultimate jutsu do Kakashi");
- **resolução** (1×, 2× ou 3×), **placa de vídeo** e **processador**;
- o **trecho relevante do log**, nunca o log inteiro: ele contém caminhos do seu PC. Troque o seu nome de usuário por `<usuario>`;
- **não anexe** `missing-code.txt` junto com capturas de tela do jogo. Os endereços sozinhos podem ser compartilhados.

## 3. Programar

### Onde fica cada coisa

| Quero mexer em… | Arquivos |
| --- | --- |
| Launcher (janela, conferência da ISO, catálogo) | `Windows\src\` |
| Hardware do PS2 emulado (IOP, SIF, GS, VU, áudio) | `motor-un5\ps2-web-recomp\runtime\` |
| Janela do jogo, controles, SDL | `motor-un5\ps2-web-recomp\host\` |
| Tradutor de código MIPS → C++ | `motor-un5\ps2-web-recomp\recomp\` |
| Build | `motor-un5\construir.bat`, `motor-un5\catalogo.ps1`, `CMakeLists.txt` |

A arquitetura completa e as correções já feitas estão em [docs/ARQUITETURA.md](docs/ARQUITETURA.md).

### Fluxo de trabalho

1. Faça a alteração.
2. Rode `motor-un5\construir.bat`. Ele é incremental: uma mudança no runtime recompila poucos arquivos.
3. Teste com o `gravar-sessao.bat` e confira o log.
4. Rode os testes do launcher (precisam de Python 3):
   ```bat
   python tests\test_import.py Windows\build\NarutoLauncherCli.exe
   python Windows\tests\test_flow.py Windows\build\NarutoLauncherCli.exe --fake-engine <fake_engine.exe> --platform windows-x64
   ```
5. Se mexeu no ps2-web-recomp, explique a alteração em `docs\ARQUITETURA.md` (o diff fica no histórico do Git).

### Boas práticas para mudanças no runtime

- **Reproduza antes de corrigir.** Descreva o caminho exato (personagens, cenário, golpe) e o sintoma no log.
- **Prove a causa no código do jogo.** Nas correções feitas até agora, o jogo esperava um comportamento específico do PS2 real, como o `close()` do `ioman` devolver o próprio descritor. Explique isso num comentário curto ao lado da correção.
- **Não desligue verificações.** Se o motor acusa código faltando, adicione o ponto de entrada em `motor-un5\entries.txt` em vez de silenciar o erro.
- **Meça desempenho em pares:** a mesma luta, antes e depois, na mesma resolução.

### Pull requests

- Um assunto por PR, com descrição do problema, da causa e de como foi testado.
- Rode `python scripts\check_privacy.py` antes de abrir o PR.
- Configure no repositório uma identidade de commit sem dados pessoais. Veja [docs/PRIVACIDADE.md](docs/PRIVACIDADE.md).

## Código de conduta

Seja respeitoso. Discussões técnicas são bem-vindas; ataques pessoais, não. Pedidos de ISO ou de binários compilados serão fechados.
