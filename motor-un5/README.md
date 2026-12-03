# Motor do Ultimate Ninja 5

Código e scripts que geram o `ps2run.exe`, o executável nativo do jogo. A base é o [ps2-web-recomp](https://github.com/snuri00/ps2-web-recomp) (MIT), commit `d8a0a45`, com as correções descritas em [../docs/ARQUITETURA.md](../docs/ARQUITETURA.md).

## Conteúdo

| Caminho | Publicar? | O que é |
| --- | :---: | --- |
| `construir.bat` | ✅ | Extrai as ferramentas, compila o motor e o launcher e atualiza o catálogo |
| `gravar-sessao.bat` | ✅ | Abre o jogo gravando programas VU1 e código faltante |
| `catalogo.ps1` | ✅ | Gera `Windows\build\Resources\engines.json` com os hashes do motor |
| `entries.txt` | ✅ | Pontos de entrada que o tradutor não encontra sozinho (só endereços) |
| `ps2-web-recomp\` | ✅ | Recompilador e runtime do PS2, com as nossas correções |
| `vu1-manifesto.txt` | ✅ | Os 63 programas VU1 do jogo (só endereços e hashes), compilados sem precisar jogar |
| `tela-16x9.txt` | ✅ | Liga a luta em 16:9; renomeie para voltar ao 4:3 |
| `habilidades.bat` | ✅ | Janela para portar personagens de uma custom e escolher jutsus, especial, item e retrato |
| `construir-60hz.bat`, `gravar-sessao-*.bat` | ✅ | Estudo de 60 Hz e gravações para investigar bugs (fotos com F8, memória, leituras) |
| `ferramentas\` | ❌ | llvm-mingw, CMake, Ninja, SDL2 e wgpu-native, baixados pelo build |
| `generated\` | ❌ | C++ traduzido do jogo |
| `dados-locais\` | ❌ | Executável e módulos do jogo, extraídos da ISO |
| `gravacao\` | ❌ | Programas VU1 gravados, logs e memory card das sessões |
| `mods\` | ❌ | Seus mods: arquivos que substituem os do disco, patches e personagens portados |
| `build\`, `build-launcher\` | ❌ | Objetos e executáveis compilados |

## Uso

1. `construir.bat`: monta tudo a partir da ISO em `..\dump_iso\`. O log fica em `construir-log.txt`.
2. `gravar-sessao.bat`: joga e grava. A resolução fica na linha `set "PS2_SCALE=2"`.
3. Rode o `construir.bat` de novo depois de jogar: os programas VU1 novos são compilados e o jogo fica mais rápido.

## Teclas dentro do jogo

| Tecla | O que faz |
| --- | --- |
| **F1** (ou L3 + R3) | Ferramenta de golpes: dano, avanço, alcance, direção, troca de golpe, jutsus, especial e item. Aberto, o painel pega o controle |
| **F2** | Bola de acerto por cima da luta (amarela = vai acertar, vermelha = acertando, cinza = já passou). Não pega o controle |
| **F3** | Pausa e continua a luta |
| **F4** | Com a luta pausada, anda um quadro do jogo (segurado, vai andando devagar) |
| **F8** | Foto da memória (com `gravar-sessao-fotos.bat`), também com a luta pausada |
| **F11** | Tela cheia |

No F1, a seção **Golpe ao vivo** mostra o último golpe feito: arraste na faixa de quadros para escolher
em que quadros ele machuca, mude o raio da bola, o osso e a velocidade da animação. Vale na hora;
**Salvar** grava em `mods\golpes-<código>.patch`. Os endereços usados estão em
[../docs/MAPA-FERRAMENTA.md](../docs/MAPA-FERRAMENTA.md).

## O que o `construir.bat` faz

| Etapa | O quê |
| --- | --- |
| 1 | Baixa (uma vez) e extrai llvm-mingw, CMake, Ninja, SDL2 e wgpu-native em `ferramentas\` |
| 2 | Compila o launcher (`Windows\`) e copia para `Windows\build\` |
| 3 | Compila o tradutor `eerecomp` e o `vurecomp` em `build-tools\` |
| 4 | `NarutoLauncherCli --extract-game`: extrai da ISO o `SLES_556.05` e os módulos `PRG\*.BIN` (menos o `ADV.BIN`, do Master Mode) para `dados-locais\`, com o nome `<endereço de carga>_<NOME>.bin` |
| 5 | `eerecomp` traduz executável e módulos para `generated\`, usando `entries.txt`; `vurecomp` compila os VU1 de `gravacao\vu1\` |
| 6 | Compila o motor (`ps2run.exe`) em `build\` |
| 7 | Copia o motor para o launcher e atualiza o catálogo com os hashes da sua ISO (`catalogo.ps1`) |

Todas as etapas são incrementais: arquivos sem mudança não são regravados nem recompilados.
