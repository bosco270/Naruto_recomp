@echo off
rem Como o gravar-sessao.bat, com a "camera de vigilancia" da memoria ligada (PS2_WATCH):
rem o log registra qual codigo do jogo le ou escreve as tabelas de personagens
rem (codigos, nomes dos arquivos de modelo/animacao/retrato e as listas do modulo de batalha).
rem Pode deixar o jogo um pouco mais lento enquanto ligado. Nada disso vale no jogo normal.
setlocal
set "PS2_WATCH=610230:16c,417cd0:4a0,4182e8:4a0,418f28:4a0,8d9000:200"
call "%~dp0gravar-sessao.bat"
