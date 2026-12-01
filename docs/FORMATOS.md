# Formatos de dados do UN5 (PAL, SLES-55605)

Levantamento feito na ISO europeia, para o kit de mods (pilar 2). Nenhum dado
do jogo está neste repositório: só a descrição dos formatos.

## Disco

| Caminho | Tamanho | Conteúdo |
|---|---|---|
| `DATA/DATA.CVM` | 725 MB | quase todo o jogo: modelos, texturas, animações, interface |
| `DATA/SOUND.AFS`, `PLVOICE.AFS`, `RPGVOICE.AFS`, `STREAM.AFS` | ~380 MB | áudio (contêiner AFS, aberto) |
| `DATA/SNDDATA.BIN` | 22 MB | banco de sons (`IECS`) |
| `PSS/` | 680 MB | vídeos |
| `PRG/*.BIN` | 5 MB | módulos de código (`MWo3`): `BTL`, `ADV`, `ETC`, textos |

## `DATA.CVM`

- Contêiner CRI ROFS (`CVMH`, `ROFSBLD`). A imagem ISO9660 interna é **embaralhada**: não há `CD001` legível, então o índice de arquivos não pode ser lido diretamente.
- Os **arquivos em si não são cifrados**: cada um é um gzip com o campo `FNAME`, que guarda o nome original (`*.tmp`). São 3.551 arquivos, cerca de 2,3 GB descompactados.
- Todos começam com `01 00 CC CC`: formato **CCS** da CyberConnect2 (o mesmo de .hack e dos outros Ultimate Ninja). Um arquivo CCS é uma sequência de seções tipadas (`0xCCCCxxxx`): cabeçalho, texturas, paletas, modelos, animações.
- Alguns nomes aparecem mais de uma vez (por exemplo `2nrwbod1.tmp`, com dois tamanhos).

`kit-mods/cvm.py` acha e extrai esses arquivos.

## Arquivos de personagem

Padrão `<grupo><código de 3 letras><parte>`. Exemplo: Naruto (Shippuden) = `nrw`.

| Arquivo | Provável conteúdo |
|---|---|
| `1nrwbod1` | modelo do corpo em batalha |
| `1nrwcutin` | imagem de corte do ultimate (37 códigos têm) |
| `2nrwbod1`, `2nrwbdy0..2`, `2nrwcha0..1` | variações do corpo e dados do personagem |
| `3nrw3pct` (+ `_f _g _i _s`) | retrato da seleção, por idioma |
| `3nrw3eye`, `3nrw3bsc` | olhos e base do retrato |
| `nrw_btl`, `nrw_nrm` | dados de batalha (19 códigos têm `_btl`) |
| `skl_nrw`, `n_skl_nrw` | golpes e jutsus (só 5 códigos: nrw, ssw, skw, sai, kkw) |
| `ifnrw`, `knnrw` | interface e outros |
| `ppt####_1nrw`, `ppt####_2nrw` | cenas do Master Mode (fora do foco) |

### Os 94 códigos encontrados

```
ank asm asw bdy chy cmn cyb ddr fir fou gar gav gaw guw guy hak hkg hnb hnt hnw
ino inw itc itw jrb jrv jrw jry kbt kbw kdm kdv kgh khm khw kib kiw kks kkv kkw
kmm kmv knk knw krn krw ksm ksw nej new nro nrt nrv nrw nwv nwx orc orw roc rov
row sai sch sco scv sec sik sin siw skn skr skv skw snw ssk ssv ssw szn szw ten
tew tmr tmw tnd tnw tov tyo tyv tyw tyy ukn ukv ymt zbz
```

### Códigos confirmados pelos retratos

| Código | Personagem | Código | Personagem |
|---|---|---|---|
| `nrw` | Naruto | `nrt` | Naruto (clássico) |
| `gaw` | Gaara | `gar` | Gaara (clássico) |
| `inw` | Ino | `ino` | Ino (clássica) |
| `hnw` | Hinata | `hnt` | Hinata (clássica) |
| `new` | Neji | `nej` | Neji (clássico) |
| `kiw` | Kiba | `kib` | Kiba (clássico) |
| `knw` | Kankuro | `knk` | Kankuro (clássico) |
| `kkw` | Kakashi | `guw` | Might Guy |
| `asw` | Asuma | `ank` | Anko |
| `ymt` | Yamato | `hnb` | Hanabi |
| `itw` | Itachi | `ksw` | Kisame |
| `ddr` | Deidara | `kbw` | Kabuto |
| `jrw` | Jiraiya | `jrb` | Jirobo |
| `kmm` | Kimimaro | `zbz` | Zabuza |
| `hak` | Haku | `fir` | Hashirama (Primeiro Hokage) |
| `hkg` | Hiruzen (Terceiro Hokage) | `fou` | Minato (Quarto Hokage) |

Padrões que aparecem: `w` no fim = versão Shippuden; a versão clássica troca a última letra
(`nrw`/`nrt`, `gaw`/`gar`, `inw`/`ino`, `hnw`/`hnt`, `new`/`nej`, `kiw`/`kib`, `knw`/`knk`).
Hokages pelo número em inglês (`fir`, `fou`). Cuidado: `jr?` não é um personagem só (`jrw` Jiraiya, `jrb` Jirobo).
Palpites para os restantes estão nas legendas de `kit-mods/extraido/galeria.html`.
Os demais códigos ainda precisam ser identificados pela galeria (`kit-mods/galeria.py`).
