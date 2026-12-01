@echo off
rem Divide o DATAE.CVM do Ultimate Ninja 4 (ISO montada no G:) em partes de 300 MB
rem dentro de dump_un4\partes (pasta fora do Git). So le o G:, nao altera nada la.
setlocal
set "RAIZ=%~dp0"
set "ORIGEM=G:\DATA\DATAE.CVM"
if not "%~1"=="" set "ORIGEM=%~1"
powershell -NoProfile -ExecutionPolicy Bypass -File "%RAIZ%scripts\dividir-arquivo.ps1" "%ORIGEM%" "%RAIZ%dump_un4\partes" 300
pause
