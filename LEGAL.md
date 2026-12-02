# Aviso legal e licenças

> Este texto explica como o projeto foi pensado para ficar do lado certo da lei e das licenças. **Não é aconselhamento jurídico.** As regras sobre engenharia reversa, cópias de segurança e marcas variam de país para país. Em caso de dúvida, consulte um advogado.

## Resumo

1. O repositório contém **somente código original e código de terceiros sob licença livre**. Nenhum código, imagem, som, vídeo ou texto do jogo.
2. Cada pessoa usa **a ISO da própria cópia** do jogo. O projeto não ajuda a obter ISOs.
3. Tudo o que é **gerado a partir do jogo** fica **só no computador de quem gerou**. Isso inclui o C++ traduzido, o `ps2run.exe` compilado, os executáveis e módulos extraídos do disco, saves, logs e capturas de tela.
4. O projeto é **gratuito e sem fins lucrativos**. Não vendemos, não cobramos acesso e não pedimos doações em troca do jogo.
5. Não somos afiliados à Bandai Namco, à CyberConnect2, à Sony, à Shueisha, ao Studio Pierrot nem a Masashi Kishimoto.

## Propriedade do jogo

*Naruto Shippuden: Ultimate Ninja 5* foi desenvolvido pela CyberConnect2 e publicado pela Namco Bandai Games (na Europa, pela Namco Bandai Games Europe). *Naruto* é obra de Masashi Kishimoto, publicada pela Shueisha. A animação é do Studio Pierrot e da TV Tokyo. Os nomes e as marcas citados aqui pertencem aos seus donos e aparecem só para identificar com qual jogo o software é compatível.

## O que pode e o que não pode ir para o repositório

| Pode | Nunca |
| --- | --- |
| Código do launcher (`Windows\src`) | ISO, BIN/CUE ou qualquer imagem de disco |
| Código do motor baseado no ps2-web-recomp (`motor-un5\ps2-web-recomp`) | `SLES_556.05` e outros executáveis extraídos do disco |
| Patches com as nossas alterações (`*.patch`) | `motor-un5\generated\` (C++ traduzido do jogo) |
| Scripts de build e gravação (`*.bat`, `*.ps1`) | `ps2run.exe` compilado: ele **contém** o código do jogo traduzido |
| Lista de endereços de código (`motor-un5\entries.txt`) | `motor-un5\dados-locais\` (executável e módulos extraídos da ISO) |
| Testes com ISOs sintéticas | Saves, save states, logs, gravações de VU1 e capturas de tela do jogo |
| Documentação | Modelos, texturas, sons ou vídeos extraídos do `DATA.CVM` ou dos `.AFS` |

O `.gitignore` já bloqueia essas pastas. Antes de publicar, rode `python scripts\check_privacy.py`. Ele também procura caminhos pessoais, e-mails e chaves.

**Releases:** publique apenas o launcher e os scripts. O motor jogável precisa ser compilado por cada pessoa, a partir da própria ISO, com o `construir.bat`. É o mesmo modelo usado pelo ps2-web-recomp e por outros projetos de recompilação.

## Relação com os projetos de origem

- **Naruto Native Launcher (macOS), licença MIT.** Este projeto começou como uma cópia desse código. A licença MIT permite copiar, modificar e redistribuir, desde que o aviso de copyright e a própria licença acompanhem o código. Por isso o arquivo [LICENSE](LICENSE) foi mantido como está. O motor jogável daquele projeto dependia de um pipeline privado do autor, que **não** foi usado aqui: o nosso motor foi gerado do zero com o ps2-web-recomp público. O código macOS (Swift/AppKit) foi retirado; uma cópia está em `_descartado\`, fora do repositório.
- **[ps2-web-recomp](https://github.com/snuri00/ps2-web-recomp), © 2026 Samir Nuri, licença MIT.** O código em `motor-un5\ps2-web-recomp` é uma cópia do commit `d8a0a45` com as nossas alterações (o histórico do Git mostra cada uma; as principais estão em `docs\ARQUITETURA.md`). O `LICENSE` original está na pasta e deve continuar lá. O próprio ps2-web-recomp orienta a manter local o C++ gerado e os binários.
- **[Dear ImGui](https://github.com/ocornut/imgui), © 2014-2025 Omar Cornut, licença MIT.** Versão 1.91.9b em `motor-un5\ps2-web-recomp\third_party\imgui`, usada no painel da ferramenta de golpes (F1). O `LICENSE.txt` original está na pasta.
- **Play!, licença BSD de 2 cláusulas.** As tabelas VLC do decodificador MPEG (`runtime/src/ipu/tables.hpp`) vêm do Play!. O aviso está em `runtime/src/ipu/NOTICE` e deve ser mantido.

## Componentes de terceiros

| Componente | Licença | Como entra no projeto |
| --- | --- | --- |
| ps2-web-recomp | MIT | Código copiado e modificado em `motor-un5\ps2-web-recomp` |
| Play! (tabelas MPEG) | BSD 2-clause | Dentro do ps2-web-recomp |
| SDL2 | zlib | Baixado pelo build; `SDL2.dll` vai junto do motor |
| wgpu-native | MIT ou Apache-2.0 | Baixado pelo build e embutido no `ps2run.exe` |
| llvm-mingw (clang, lld, libc++) | Apache-2.0 com exceção LLVM | Baixado pelo build; só ferramenta |
| CMake | BSD 3-clause | Baixado pelo build; só ferramenta |
| Ninja | Apache-2.0 | Baixado pelo build; só ferramenta |

As ferramentas são baixadas dos repositórios oficiais e não são redistribuídas por este projeto.

## Mods

O objetivo futuro é um kit para criar mods de personagens. Para continuar dentro dessas regras, um mod deve ser distribuído como **diferença** (patch) aplicada sobre a cópia do usuário, nunca com arquivos originais do jogo dentro. O conteúdo novo criado pelo autor do mod pertence a ele.

## Remoção

Se você é detentor de direitos e entende que algo aqui viola esses direitos, abra uma *issue* ou entre em contato com os mantenedores. O conteúdo será analisado e removido, se for o caso.
