# Privacidade e publicação

A pasta de trabalho de quem desenvolve tem a ISO, código gerado do jogo, logs com caminhos do PC, saves e ferramentas baixadas. Nada disso pode ir para o GitHub. Este guia explica como publicar só o que deve ser publicado.

## Antes de cada commit ou PR

```bat
python scripts\check_privacy.py
python tests\test_privacy.py
```

O `check_privacy.py` confere uma **lista explícita** de arquivos públicos (`PUBLIC_FILES` e `PUBLIC_TREES` no próprio script) e falha se encontrar:

- caminhos de pastas pessoais do Windows, do Linux ou do macOS;
- e-mails (exceto `@users.noreply.github.com`);
- prefixos de tokens e chaves (GitHub, AWS, OpenAI…) ou chaves privadas;
- arquivos binários ou links simbólicos dentro da lista pública.

Ao criar um arquivo novo que deve ser publicado, adicione-o à lista. O script mostra **onde** está o problema, mas nunca o valor encontrado.

Essas verificações reduzem o risco de vazamento, mas não detectam tudo. Revise o que você está publicando.

## Exportar um pacote do código-fonte

```bat
python scripts\export_source.py dist\naruto-native-launcher-source.zip
```

Gera um ZIP só com os arquivos da lista pública, com datas e permissões normalizadas e sem metadados. Use-o para releases de código-fonte.

## Identidade dos commits

Criar uma conta nova no GitHub não muda o nome e o e-mail que o Git grava nos commits. Antes do primeiro commit, configure a identidade **neste repositório**, com o seu apelido público e o e-mail *noreply* do GitHub (Settings → Emails):

```bat
git config --local user.name "SEU_APELIDO"
git config --local user.email "ID+SEU_APELIDO@users.noreply.github.com"
python scripts\check_privacy.py --git
```

O modo `--git` confere a identidade dos próximos commits, o que está preparado no índice e todo o histórico, inclusive arquivos já apagados. O `.gitignore` não remove nada que já foi commitado.

## Dados locais durante o uso

- Logs e saídas de `--inspect`/`--plan` contêm caminhos do seu PC. Ao reportar um problema, copie só o trecho relevante e troque o seu usuário por `<usuario>`.
- O launcher guarda a última ISO escolhida em `HKEY_CURRENT_USER\Software\NarutoNativeLauncher`.
- Saves, ELF extraído e logs do launcher ficam em `%APPDATA%\NarutoNativeLauncher\`.
- O processo do jogo recebe só as variáveis de ambiente essenciais do Windows e as opções `PS2_*`. Chaves e tokens de outras ferramentas não são repassados.
