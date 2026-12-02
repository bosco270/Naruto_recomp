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
O laboratório coloca lá as animações que você escolher:

1. Escreva em `motor-un5\mods\laboratorio.txt`, uma linha por personagem: `kkw: ANM_pnrwkcn10`
   (quem recebe, dois-pontos, os nomes das animações; o dono sai do nome: `pnrw` = Naruto Shippuden).
2. Abra pelo `gravar-sessao.bat`: ele monta o arquivo sozinho a partir da sua ISO (só quando a receita muda).
3. Na luta, F1 → coluna **Animação** de um golpe → escolha a animação (a busca aceita `nrw`, `pnc`...).
   Vale na hora; o **Salvar** guarda para as próximas lutas (a receita precisa continuar na pasta).

Evite animações com clone (ex.: `ANM_pnrwkcn30`): elas usam o esqueleto do clone, que o outro não tem.
Na mão, para uma animação só: `python kit-mods\animacao.py --destino ... --origem ... --anim ... --saida ...`.
