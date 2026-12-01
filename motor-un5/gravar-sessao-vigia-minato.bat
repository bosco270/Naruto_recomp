@echo off
rem Estudo do especial do Minato (o "buff" com aura): vigia os campos do lutador do jogador 1
rem que o especial liga (marca em +0x3C, ativo em +0x164/+0x168, multiplicador 1,15 em +0x188,
rem efeito da aura em +0x8A0). O registro anota cada mudanca de valor e o codigo que escreveu.
rem F8 tira uma foto da memoria (para conferir onde o lutador ficou nesta luta).
rem Mesma luta da foto: modo treino, Minato (jogador 1) contra Naruto (jogador 2).
rem Deixa o jogo um pouco mais lento enquanto ligado.
setlocal
set "PS2_WATCH=d6a1e0:4,d6a308:8,d6a32c:4,d6aa44:c"
set "PS2_WATCH_MUDANCAS=1"
set "PS2_FOTOS=%~dp0gravacao\fotos"
mkdir "%PS2_FOTOS%" 2>nul
call "%~dp0gravar-sessao.bat"
