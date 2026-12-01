# Pesquisa técnica

As medições abaixo vieram do projeto original (Naruto Native Launcher para macOS), feitas com o motor privado do autor e com o emulador [Play!](https://github.com/jpd002/Play-/tree/1f27232772e484bfb79364b751b84f41f4c87481). Elas descrevem o jogo, não a plataforma, e valem para o port de Windows. Medições novas devem ser acrescentadas aqui, com data e configuração.

## Campos, FPS e tempo da luta

| Medida | O que conta |
| --- | --- |
| Campos e VBlank | Cadência de vídeo da máquina emulada (50/s no PAL) |
| Ciclos gráficos do jogo | Trabalho de renderização submetido pelo jogo |
| Imagens entregues à janela | O que o PC conseguiu apresentar, incluindo imagens repetidas |
| Imagens distintas | Mudanças reais nos pixels |

Na versão europeia PAL, o combate roda a **50 campos/s e cerca de 25 atualizações do jogo por segundo**. A versão japonesa NTSC mediu **60 campos/s e 30 atualizações/s**. O `fps` da barra de título do `ps2run.exe` conta campos, não quadros distintos.

Nas lutas analisadas, um divisor de espera igual a 2 sincroniza o ciclo gráfico com os campos. Uma captura de 240 campos a 60 campos/s teve 120 imagens distintas, repetidas em pares. Filmes, telas estáticas e outros modos podem se comportar de outro jeito.

Reduzir o divisor de 2 para 1 (ensaio de 1.200 campos) aumentou as chamadas de início gráfico, do dispatcher de batalha e do relógio de 600 para 1.198, e o relógio também quase dobrou. Ou seja: **mais quadros pelo divisor = jogo mais rápido**. Qualquer patch de FPS precisa ser medido também pelo tempo da luta, pelos comandos e pela animação.

## Versão japonesa × europeia a 60 Hz

Especial conjunto Naruto e Sakura contra Shizune e Tsunade, na Vila da Folha, com o segundo controle neutro. A duração vai da pausa à retomada do relógio da batalha.

| Versão e execução | Campos/s | Campos entre pausa e retomada | Duração |
| --- | ---: | ---: | ---: |
| Europa original no Play! | 50 | 1.379 | 27,58 s |
| Japão original no Play! | 60 | 1.589 | 26,48 s |
| Recompilação europeia PAL | 50 | 1.382 | 27,64 s |
| Recompilação europeia forçada a 60 campos/s | 60 | 1.384 | 23,07 s |

O especial japonês durou cerca de 4% menos que o europeu. A versão europeia forçada a 60 Hz ficou 3,42 s mais curta que a japonesa: **trocar só a frequência não reproduz o comportamento da versão japonesa**.

Durante a luta normal, as duas versões usam o mesmo passo de ponto fixo Q24 no relógio, aplicado 25 vezes/s no PAL e 30 vezes/s no japonês. O relógio japonês avança cerca de 20% mais rápido por segundo real nesse trecho.

## Desempenho (motor original)

- **VIF.** Agrupar comandos vazios e copiar vetores V4-32 contíguos em lote preservou ordem e estado. Em microbenchmarks isolados, ficou 9,4× e 2,8× mais rápido; no jogo completo, a diferença foi pequena.
- **Memória gráfica.** Alocar buffers de leitura sob demanda reduziu o pico de memória em 84 a 104 MB em 2×. Em 1×, a diferença foi pequena.
- **Primeiros segundos da luta.** Em 2×, um replay manteve a lógica perto de 25 FPS enquanto a janela recebeu cerca de 14,5 imagens/s nos dois primeiros segundos. Inclui aquecimento e preparação gráfica.
- **Fechamentos no combate.** Vieram de destinos de chamadas indiretas ausentes do código traduzido. A cobertura foi ampliada lendo as tabelas de métodos do módulo de batalha: 438 tabelas e 2.655 métodos.

## Achados do port de Windows

- O jogo carrega código de 8 módulos `MWo3` (formato de overlay do CodeWarrior) em `PRG\`: `BTL.BIN` (batalha), `ADV.BIN` (Master Mode), `ETC.BIN` e os textos de 5 idiomas. Os módulos carregados na memória são idênticos aos arquivos do disco.
- O cabeçalho `MWo3` tem: magic, versão, endereço de carga, tamanho de texto, tamanho de dados, tamanho de bss, início e fim da tabela de construtores, e o nome do arquivo.
- Nas lutas, `PMODE = 0x7F67`: os dois circuitos de saída leem o mesmo framebuffer com uma linha de diferença, misturados a ~50%.
- O módulo de som `SNDBASE.IRX` usa RPC manual (`sceSifGetNextRequest`/`sceSifExecRequest`) e espera que `close()` devolva o descritor. Detalhes em [ARQUITETURA.md](ARQUITETURA.md).

## Como medir

1. **Mesma situação:** mesma luta, arena, entrada e duração, comparando em pares e invertendo a ordem dos testes.
2. **Registre:** campos/s, imagens entregues/s, percentil 99 do tempo entre imagens, pico de memória, resolução, CPU e GPU.
3. **Para mudanças de FPS:** meça também o relógio da luta, a resposta do controle e a duração de um especial.
