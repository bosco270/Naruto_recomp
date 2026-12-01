@echo off
rem Divide a ISO da custom (dump_iso_custom\*.iso) em partes de 300 MB dentro de
rem dump_iso_custom\partes, para o Claude conseguir ler a ISO inteira. Nada disso vai para o Git.
setlocal
set "PASTA=%~dp0..\dump_iso_custom"
set "ISO="
for %%F in ("%PASTA%\*.iso") do if not defined ISO set "ISO=%%~fF"
if not defined ISO (
  echo Nao achei nenhuma ISO em dump_iso_custom.
  pause
  exit /b 1
)
echo Dividindo "%ISO%"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0dividir-arquivo.ps1" -Arquivo "%ISO%" -Saida "%PASTA%\partes"
pause
