@echo off
rem Estudo: como o gravar-sessao.bat, mas a tecla F8 grava "fotos" da memoria do PS2 (32 MB cada)
rem em gravacao\fotos\foto-QUADRO.bin. F8 comeca uma rajada: uma foto a cada 10 quadros durante
rem 300 quadros (6 segundos, 30 fotos, uns 1 GB); outro F8 para antes. Fica fora do Git.
rem Para uma foto so por F8, apague a linha do PS2_FOTOS_RAJADA.
setlocal
set "PS2_FOTOS=%~dp0gravacao\fotos"
set "PS2_FOTOS_RAJADA=300"
set "PS2_FOTOS_INTERVALO=10"
mkdir "%PS2_FOTOS%" 2>nul
echo F8 grava 6 segundos de fotos da memoria (outro F8 para). As fotos vao para %PS2_FOTOS%
call "%~dp0gravar-sessao.bat"
