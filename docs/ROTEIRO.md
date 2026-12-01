# Roteiro

O projeto tem três objetivos, nesta ordem. O Master Mode (história) **não** faz parte do foco.

## Pilar 1 — Modo batalha polido

Meta: Free Battle estável, responsivo e sem travadas, em qualquer personagem e cenário.

| Etapa | O que é | Por que importa |
| --- | --- | --- |
| 1.1 Build a partir da ISO | O `construir.bat` extrai o executável e os módulos de batalha (`PRG\BTL.BIN`, `PRG\TEXT*.BIN`) direto da ISO e gera tudo sozinho | Qualquer pessoa monta o projeto do zero; base para colaboração |
| 1.2 Ciclo de VU1 automático | Programas gravados em `gravacao\vu1` são compilados no próximo build | Cada partida jogada deixa o jogo mais rápido |
| 1.3 Cobertura total dos golpes | Ler as tabelas de métodos dos personagens no `BTL.BIN` e traduzir todos os golpes de uma vez | Nenhum fechamento por golpe ainda não usado; primeiro mapa de "como um personagem é feito" |
| 1.4 Medição | Tempo por quadro de EE, VU1, GS e áudio; latência do controle | Otimizar com números, não no palpite |
| 1.5 Travadas e gráficos | Cache de shaders, leitura do disco, imagem congelada no especial. **Feito:** tela listrada nos ultimates (temporização do `XGKICK`) e "farinha preta" nas sombras (22/11) | Experiência sem engasgos |
| 1.6 Fluidez acima de 25 FPS | Estudo de 60 Hz e de interpolação de quadros, sem mudar o tempo da luta (ver `PESQUISA.md`) | Taxa de atualização moderna |
| 1.7 Imagem moderna | **Feito (22/11):** 3× (Full HD) por padrão, reduzido com suavização, tela cheia. 6× (4K) existe mas pesa demais na GPU por enquanto. Falta: tela 16:9 sem esticar. Pacotes de texturas de terceiros ficam fora do projeto (22/11): pouco ganho na luta e licença incerta | Visual de remaster sem depender de material de terceiros |

## Pilar 2 — Kit de personagens

Meta: criar e distribuir skins, golpes e personagens novos, como *patches* sobre a cópia do usuário.

| Etapa | O que é |
| --- | --- |
| 2.1 Mapa dos dados | Formatos do `DATA.CVM` e dos `.AFS`; lista de personagens, atributos, suportes. **Em andamento:** `DATA.CVM` mapeado (3.551 arquivos CCS com nome, 94 códigos de personagem; ver `docs/FORMATOS.md` e `kit-mods/cvm.py`) |
| 2.2 Camada de mods no motor | Pasta `mods\` cujos arquivos substituem os do disco na hora da leitura, sem alterar a ISO. **Feito:** arquivos, patches de memória, sons novos (`.som`) e fichas de personagem (`.lutador`) |
| 2.3 Mods de dados | Skins (texturas), atributos, troca de personagens nos slots existentes |
| 2.4 Visualizador/exportador | Ver e exportar modelos e animações para ferramentas comuns, e importar de volta |
| 2.5 Personagens novos | Slots novos no elenco e golpes novos. Como o motor é recompilado, golpes novos podem ser escritos em C++ e ligados às tabelas de métodos. **Em andamento (dez/2026):** porte de personagens da custom UN6 A35 pela janela `habilidades.bat`, sem precisar de IA (ficha, código próprio, arquivos, som, vaga na grade e retrato). Iruka jogável; Tobi entra na luta, mas o ultimate ainda não sai |
| 2.6 Escolher as habilidades por lista (**feito:** aba "2. Habilidades" do `habilidades.bat`) | Provisório, enquanto não dá para portar as cenas dos ultimates: o personagem portado vem com o moveset dele, e as habilidades se escolhem numa janelinha. Uma linha para cada vaga (especial Y + bolinha, baixo + bolinha, cima + bolinha), cada uma com a lista do que existe no UN5: os buffs "Chakra Release" (tabela de buffs `0x5A8260`, 100 bytes cada: ataque, defesa, velocidade, aura) e os jutsus da tabela `0x5AC2E0`. Primeiro uso: o Kakashi clássico, que já tem o buff do Sharingan (estado 73) no Y + bolinha. Vira o primeiro passo da ferramenta de portar personagens |

## Pilar 3 — Online

Meta: lutas pela internet entre duas pessoas com o mesmo build.

| Etapa | O que é |
| --- | --- |
| 3.1 Determinismo | Mesmas entradas ⇒ mesmo estado de RAM, em PCs diferentes. Teste automático de replay |
| 3.2 Netplay por atraso (*lockstep*) | Os dois jogos trocam as entradas de cada quadro e só avançam juntos |
| 3.3 Conexão | P2P com relay para quem está atrás de NAT; sala/código de convite |
| 3.4 Rollback | Prever a entrada do outro e corrigir voltando o estado; exige salvar o estado do jogo muito rápido |

Referência: o PCSX2 Online, fork antigo do PCSX2 com netplay ponto a ponto, rodou Ultimate Ninja 3.
