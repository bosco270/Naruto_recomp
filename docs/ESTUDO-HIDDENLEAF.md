# Estudo do HiddenLeaf (projeto amigo)

O **HiddenLeaf** (dfdx047/HiddenLeaf) roda o *Naruto Shippuden: Ultimate Ninja 5* europeu (SLES-55605) nativo no Android, também por recompilação estática, mas a partir do [PS2Recomp](https://github.com/ran-j/PS2Recomp). O vídeo usa o GS do ARMSX2/PCSX2. O autor liberou o projeto para estudo. A cópia local fica em `projeto_amigo\` e **fora do Git**.

> **Licença:** a cópia não traz arquivo de licença. Até o autor publicar uma (ou autorizar por escrito com uma licença compatível com a MIT deste projeto), **não copiamos código** dele: só aprendemos com a documentação e reimplementamos. O GS do PCSX2/ARMSX2 que ele usa é GPL e não pode entrar aqui sem mudar a licença do projeto.

## O que aprendemos sobre o UN5

- **Sombras:** o jogo copia o buffer de profundidade (Z24) para outra página (`0x1E0`, largura 4; no arranjo do Ougi, as páginas se trocam com `0x1C0`). Depois desenha **volumes de sombra no canal vermelho**, comparando com a profundidade da cena, e aplica o resultado. Só uma cópia final vai para `0x70`, que é o que o `DISPFB 0x1070` mostra.
- **Texturas escondidas:** fumaça, poeira e clarões ficam nos **8 bits de cima** da tela (`0x70`) e do Z24 (`0xF0`), em `PSMT8H`/`PSMT4HL`/`PSMT4HH`. São enviadas uma vez no boot (`sceGsExecLoadImage`). Qualquer escrita que suje esses bits estraga os efeitos.
- **`ZTE=0`:** com o teste de profundidade desligado, o GS não testa **nem grava** a profundidade. A cópia final do UN5 usa `ZTE=0` com o Z apontando para a própria origem. *Nosso motor (GPU) já respeita isso.*
- **Arredondamento:** EE e VU arredondam **em direção a zero**, exceto o `DIV.S` da FPU. Eles corrigiram isso operação por operação. Ligar no EE inteiro quebrou menus em outro projeto. *Nosso motor não emula; experimento em andamento (abaixo).*
- **VIF `UNPACK` V2/V3:** o hardware põe valores específicos em Z/W (V2 repete X Y; V3 às vezes lê o 4º componente do fluxo). Referência: `Vif_UnpackSSE.cpp` do PCSX2, "tested on ps2". *Ainda não conferido no nosso `vif.cpp`.*
- **Microprogramas:** nas 13 cenas que eles gravaram, só há **24 microprogramas distintos**, reenviados o tempo todo.

## Desempenho (para o pilar 1.4)

- Nas quedas deles, o gargalo era **esperar a GPU** (transferências `IMAGE` e o *present FIFO*), não a CPU. Com menos apresentações por segundo, o jogo andava mais rápido.
- O maior ganho num portátil foi **fixar EE e VU1 nos núcleos rápidos** (quadros acima de 44 ms caíram de 8,1% para 1,6%).
- Outras ideias deles: IOP numa thread própria, pular laços de espera ociosos (*idle thread skip*, *yield loop skip*), cache de blocos do IOP e reaproveitar buffers de transferência.
- O ARMSX2 dá 50 quadros/s estáveis na luta nos mesmos aparelhos: o jogo cabe folgado no orçamento.

## Experimento aberto: farinha preta

- `motor-un5\gravar-sessao-arredondamento.bat` (`PS2_VU_ROUND=zero`): o VU1 passa a arredondar em direção a zero. A sombra compara profundidades quase iguais (o volume e o chão), e um bit de arredondamento pode inverter a comparação ponto a ponto.
- Se a farinha sumir, vira padrão e o mesmo vale conferir no VU0 e no EE, com cuidado.
