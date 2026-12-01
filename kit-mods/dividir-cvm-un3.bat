@echo off
rem Divide o DATAE.CVM do Ultimate Ninja 3 (ISO montada no G:) em partes de 300 MB
rem dentro de dump_un3\partes, para o estudo dos formatos. Nada disso vai para o Git.
setlocal
set "ORIGEM=%~1"
if not defined ORIGEM set "ORIGEM=G:\DATA\DATAE.CVM"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0dividir-arquivo.ps1" -Arquivo "%ORIGEM%" -Saida "%~dp0..\dump_un3\partes"
pause
