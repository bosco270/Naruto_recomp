# Kit de mods (pilar 2)

Ferramentas para abrir os dados de personagens da **sua** cópia do jogo. Tudo roda
localmente, e o que é extraído fica em `kit-mods/extraido/`, que está fora do Git:
arquivos do jogo nunca vão para o repositório.

## `cvm.py`: listar e extrair o `DATA.CVM`

```
python kit-mods\cvm.py listar  dump_iso\SUA.iso --filtro "*nrw*"
python kit-mods\cvm.py extrair dump_iso\SUA.iso kit-mods\extraido --filtro "*nrw*"
python kit-mods\cvm.py listar  dump_iso\SUA.iso --json > kit-mods\extraido\lista.json
```

Leva uns 10 segundos para varrer os 760 MB. Precisa só do Python 3.

## `ccs.py`: texturas em PNG

```
python kit-mods\ccs.py secoes kit-mods\extraido\3nrw3pct.ccs
python kit-mods\ccs.py png    kit-mods\extraido\3nrw3pct.ccs kit-mods\extraido\png
```

Por enquanto converte texturas de 4 e 8 bits com paleta (retratos, cortes de ultimate, interface).

## `galeria.py`: quem é cada código

```
python kit-mods\galeria.py dump_iso\SUA.iso
```

Gera `kit-mods\extraido\galeria.html` com o retrato de cada código de personagem.

## O que já sabemos

Formato do contêiner e lista de códigos de personagem: [`docs/FORMATOS.md`](../docs/FORMATOS.md).

## Próximos passos

1. ~~Converter um retrato `3???3pct` em PNG~~ (feito: `ccs.py`, `galeria.py`).
2. Confirmar a tabela de códigos → personagens pela galeria.
3. Ler as seções de modelo e animação do CCS.
4. Trocar uma textura e reempacotar (gzip com o mesmo nome, no mesmo lugar) para o primeiro mod de skin.

## Portar um personagem de uma custom (sem precisar de IA)

O caminho fácil é a janela `motor-un5\habilidades.bat`:

1. **Aba "1. Portar da custom"**: escolha a ISO da custom (`dump_iso_custom\*.iso`) e clique em
   **Analisar**. Aparece a lista dos personagens novos dela:
   - **Risco**: BAIXO (verde) quando tudo o que ele usa vem junto; MÉDIO/ALTO quando a custom faz coisas
     por conta própria que podem não vir (avisos), e aí ele pode travar ao entrar na luta.
   - **Parecido com**: o personagem do UN5 com mais animações iguais, que é o melhor **modelo**
     (de onde vêm os arquivos de reserva, o som de reserva e o Y + bolinha). Acima de 60% é quase certo.
   - **Corpo**: altura x largura da caixa do corpo (a ficha guarda isso; o Kisame é 180x140, o Naruto
     150x110). O desenho compara o corpo dele com o do modelo escolhido.
2. Escolha um personagem, confira o modelo e a vaga, e clique em **Portar**.
3. Rode o `construir.bat` (o código próprio dele entra na montagem).
4. **Aba "2. Habilidades"**: escolha os jutsus (para o cima + bolinha, prefira um número **par**, cha0: a regra ajuda, mas nos testes nem sempre fez diferença), o especial, o item
   e, se quiser, um retrato PNG para a seleção. A caixa **Buscar** filtra as listas por nome ou código.

Pela linha de comando é o mesmo:

```
python kit-mods\analisar_custom.py "dump_iso_custom\UN6 A35.iso"
python kit-mods\novo_personagem.py --custom "dump_iso_custom\UN6 A35.iso" --id 101 --novo-id 21 --codigo nrz --nome "Naruto" --modelo 3
python kit-mods\selecao.py dump_iso\SUA.iso motor-un5\mods --png meu_retrato.png:21
```

O que cada um faz:
- `analisar_custom.py`: a lista com risco, tamanho, corpo e parecidos (grava `extraido\analise-*.json`).
- `novo_personagem.py`: o porte inteiro (ficha, código, arquivos, som, vaga, grade, seleção).
- `portar_custom.py`: só a ficha, o código próprio, os arquivos e o som (o `novo_personagem.py` chama).
- `selecao.py`: os retratos da tela de seleção (uma folha nova no `charsel1.ccs`, até 9 retratos).

Limites de hoje: a grade da seleção tem uma casa vazia (para mais personagens, abra uma coluna em
`mods\grade.patch` e `mods\codigo.txt`); a pasta de arquivos do jogo tem poucos lugares livres para
arquivos novos (o motor tira de lá arquivos que só o Master Mode usa, veja `kSpareEntries` em `mods.cpp`).

### O que a ferramenta já acerta sozinha (e o que ainda não)

- O triângulo + bolinha vem sempre do **modelo** (padrão do jogo); o cima + bolinha só vem do modelo
  quando a custom tirou o do personagem. Os golpes que esse comando cita são procurados no personagem
  pelo conteúdo, porque a numeração muda de um para outro.
- Os endereços dentro dos dados que vêm junto com o código (fora da ficha) são corrigidos. No Tobi,
  sem isso, a tela ficava preta ao começar a luta.
- O registro do construtor passa a pedir os jutsus do jogo, não os da tabela aumentada da custom
  (no Tobi ficava pedindo os jutsus 216 e 217, que não existem no UN5).
- **Ainda não:** o ultimate do Tobi não sai no triângulo + bolinha; o Iruka arremessa 1 kunai no chão
  em vez de 3 (no modo especial vão as 3).

## Laboratório de golpes (golpes de outros personagens)

O jogo só acha a animação de um golpe dentro do arquivo do próprio personagem (`2???bod1.ccs`).
O laboratório coloca lá as animações que você escolher, a partir da sua ISO:

1. Na luta, F1 → botão **Trocar** de um golpe → escolha o golpe de outro personagem pelo nome.
   Ou marque golpes em **Avançado → Laboratório**.
2. O painel monta o arquivo em segundo plano (uns segundos); quando aparecer **Pronto**, volte para a
   seleção e escolha o personagem de novo.
3. **Voltar ao original** tira tudo do personagem, inclusive os golpes trazidos.

Por baixo é o `kit-mods\laboratorio.py` com a receita `motor-un5\mods\laboratorio.txt`
(`kkw: ANM_pnrwkcn10 ...`). Ele também roda ao abrir pelo `gravar-sessao.bat` e só remonta quem mudou.
Golpes com clone, arma ou efeito chegam sem essa parte; os que não dá para levar aparecem em cinza.
Na mão, para uma animação só: `python kit-mods\animacao.py --destino ... --origem ... --anim ... --saida ...`.

## Estúdio de golpes (dentro do jogo)

Para ver e ajustar o acerto de um golpe sem sair da luta (modo treino):

1. **F2** liga a bola de acerto por cima da luta: amarela = o golpe ainda vai machucar, vermelha =
   machucando agora (quem encostar nela leva o golpe), cinza = já passou.
2. **F3** pausa e **F4** anda um quadro por vez, para olhar o golpe com calma.
3. **F1 → Golpe ao vivo**: o último golpe feito aparece com a faixa de quadros da animação. Arraste na
   faixa para escolher os quadros em que ele machuca; mude o **Raio** (tamanho da bola), o **Osso**
   (parte do corpo que leva a bola) e a **Velocidade da animação**. Faça o golpe de novo para ver.
4. **Salvar** grava tudo em `motor-un5\mods\golpes-<código>.patch`.
5. **Cortar e emendar a animação deste golpe** (no estúdio): escolha um trecho da animação ("do quadro
   3 ao 9") e, se quiser, emende depois um trecho de outra animação do mesmo personagem. **Montar a
   animação** grava na receita do Laboratório (`ANM_pkkwpnc10=ANM_pkkwpnc10[0-5]+ANM_pkkwpnc20[3-13]`) e
   monta o arquivo com o jogo aberto; volte para a seleção e escolha o personagem de novo. Os quadros
   do acerto acompanham o corte. **Voltar a animação original** desfaz. Por baixo é o
   `kit-mods\anim_quadros.py` (os pedaços vêm sempre do arquivo original: editar de novo não acumula).
6. **Árvore de combos** (botão no estúdio): todos os combos do personagem em árvore (no chão, no ar,
   agarrões). Clique num golpe para abrir no estúdio. **+ Golpe novo depois deste** cria um golpe no
   fim do combo (cópia de um que já vem ali; depois troque a animação e o acerto). **Comparar com outro
   personagem** lista o que o modelo tem e este não; **Trazer** copia o golpe e os que vêm depois dele,
   com as animações que faltarem. As listas crescem na memória extra do motor e o golpe novo vale
   quando o personagem é escolhido de novo (Salvar já é feito sozinho).

Os quadros do acerto contam o tempo do golpe, não a animação: depois de mudar a velocidade, confira de
novo em que quadros ele machuca. Hoje a bola é exata no Kakashi (base dos personagens novos); em alguns
golpes de outros personagens ela ainda não aparece ou aparece atrasada.
