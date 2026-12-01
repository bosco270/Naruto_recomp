@echo off
rem Como o gravar-sessao.bat, mas o registro (gravacao\sessao-*.log) lista cada arquivo
rem que o jogo le das pastas carregadas, uma vez cada, com o quadro em que leu.
rem Serve para descobrir quais arquivos um personagem precisa para entrar na luta.
setlocal
set "PS2_MODS_LOG=1"
call "%~dp0gravar-sessao.bat"
