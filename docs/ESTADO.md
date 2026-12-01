# Estado do projeto

Última atualização: 1º de dezembro de 2026. Versão de referência: Ultimate Ninja 5 europeu, PAL, `SLES_556.05`.

## O que funciona

Testado num PC com Windows, processador de 12 núcleos e AMD Radeon RX 6600M:

- boot, seleção de idioma, vídeos, tela de título, New Game, Mode Select;
- **Free Battle completo**: seleção de personagens, carregamento, lutas inteiras com vários personagens e cenários, volta ao menu;
- teclado e gamepad;
- save e load no memory card;
- renderização pela GPU via WebGPU, em resolução interna 1×, 2× ou 3×;
- nenhum fechamento por código faltando nas sessões de teste;
- velocidade média entre 43 e 50 campos/s (o PS2 PAL roda a 50).

## Números atuais

| Item | Valor |
| --- | --- |
| Pontos de entrada em `entries.txt` | 5.887 |
| Unidades de C++ geradas | 435 (executável, batalha, `ETC` e textos de 5 idiomas) |
| Programas VU1 compilados | 136 (os demais são interpretados) |
| Tempo de build completo | ≈ 3 min com 12 núcleos; incremental em segundos |

## Problemas conhecidos

| Problema | Situação / pista |
| --- | --- |
| **Quedas de FPS e pequenas travadas** | Suspeitas: programas VU1 ainda interpretados, compilação de shaders na primeira vez que um efeito aparece e leitura do disco durante a luta. Precisa de medição |
| **Estalos no áudio** | Acontecem quando o jogo fica abaixo de 50 campos/s; devem sumir com o desempenho |
| **"Sombras" estranhas nos personagens** | Provavelmente no contorno cel-shaded (cópia do modelo desenhada por trás); falta print de perto para confirmar |
| **Imagem congelada e misturada num golpe especial** | Visto uma vez (Kakashi × Lee); não se repetiu. O jogo pode ter trocado o framebuffer exibido |
| **Filtro antitremulação** | O jogo mistura os dois circuitos de saída (`PMODE 0x7F67`); o runtime mostra só um, então a imagem fica mais nítida que o original |
| **Só uma ISO no catálogo** | O launcher aceita apenas o hash cadastrado; outras ISOs com o mesmo executável precisam ser adicionadas |
| Master Mode | Fora do foco. Fecha ao entrar porque o módulo `ADV.BIN` não é traduzido |

## Kit de mods

- Pasta `motor-un5\mods\`: arquivos que substituem os do disco, patches de memória, sons e fichas de personagem.
- Personagens portados da custom UN6 A35 com a janela `motor-un5\habilidades.bat`:
  - **Iruka**: jogável, com som, triângulo + bolinha, carregar chakra, provocação e retrato na seleção. Pendente: no chão arremessa 1 kunai em vez de 3.
  - **Tobi**: entra na luta (a tela preta foi corrigida). Pendente: o ultimate não sai no triângulo + bolinha.
- Kakashi clássico (UN3) e Naruto (UN4) portados antes, por outro caminho (`portar_lutador.py`).

## Próximos passos

O roteiro completo, com os três pilares (modo batalha, kit de personagens e online), está em [ROTEIRO.md](ROTEIRO.md). As etapas **1.1 (build a partir da ISO)** e **1.2 (VU1 automático)** estão implementadas no `construir.bat` e aguardam validação no Windows. Próxima: **1.3, cobertura total dos golpes**.
