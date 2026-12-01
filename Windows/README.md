# Launcher para Windows

Launcher nativo Win32 em C++17, sem dependências externas. Ele confere a ISO, encontra o motor certo no catálogo e inicia o jogo. Os mesmos fontes também compilam no Linux (só a linha de comando), para testes.

## Compilar

O jeito normal é rodar `..\motor-un5\construir.bat`: ele compila o motor e este launcher e copia tudo para `build\`.

Para compilar só o launcher, com llvm-mingw ou Visual Studio 2022, CMake e Ninja:

```bat
cmake -S Windows -B Windows\build-dev -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build Windows\build-dev
ctest --test-dir Windows\build-dev --output-on-failure
```

## Arquivos gerados em `build\`

| Arquivo | Função |
| --- | --- |
| `NarutoLauncher.exe` | Janela do launcher |
| `NarutoLauncherCli.exe` | Mesma lógica pela linha de comando (`--inspect`, `--plan`, `--smoke-test`) |
| `Resources\engines.json` | Catálogo: hash da ISO e do executável → motor e hash do motor. Gerado pelo `motor-un5\catalogo.ps1` |
| `Resources\Engines\europe-sles-55605\` | `ps2run.exe` e `SDL2.dll` (**contém código do jogo: não publicar**) |

## Como o launcher decide se pode jogar

1. Lê a ISO (ISO9660), acha o `SYSTEM.CNF` e o executável, e calcula o SHA-256 da imagem inteira e do executável.
2. Procura no catálogo um perfil com os dois hashes **e** com `"platform": "windows-x64"`.
3. Antes de iniciar, confere o SHA-256 do `ps2run.exe` e das bibliotecas. Se não baterem, aparece "O motor do jogo foi alterado"; basta rodar o `catalogo.ps1` ou o `construir.bat`.
4. Inicia o motor num *Job Object* (se o launcher fechar, o jogo fecha junto), com ambiente mínimo e log privado em `%APPDATA%\NarutoNativeLauncher\Games\<perfil>\`.

## Testes

| Teste | O que cobre |
| --- | --- |
| `..\tests\test_import.py` | 13 casos de leitura de ISO: imagens corrompidas, ciclos, limites, serial errado, perfil sem ELF correspondente |
| `tests\test_flow.py` | 15 casos de fluxo completo com um motor falso: plano, extração do ELF, filtro de ambiente, caminhos com acento, motor adulterado, fuga de caminho, plataforma errada, timeout |

Os testes usam ISOs sintéticas e nunca precisam de dados do jogo.
