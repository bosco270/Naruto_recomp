@echo off
rem Divide o DATA.CVM do Ultimate Ninja 5 (ISO montada como unidade) em partes de 300 MB
rem dentro de dump_iso\partes, para comparar com o Ultimate Ninja 3. Nada disso vai para o Git.
rem Acha sozinho a unidade em que a ISO do UN5 esta montada (ou use: dividir-cvm-un5.bat G:).
setlocal
set "UNIDADE=%~1"
if not defined UNIDADE for %%L in (D E F G H I J K L M N O P Q R S T U V W X Y Z) do if exist "%%L:\SLES_556.05" set "UNIDADE=%%L:"
if not defined UNIDADE (
  echo Nao achei a ISO do UN5 montada. Monte a ISO com dois cliques e rode de novo.
  pause
  exit /b 1
)
echo ISO do UN5 encontrada em %UNIDADE%
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0dividir-arquivo.ps1" -Arquivo "%UNIDADE%\DATA\DATA.CVM" -Saida "%~dp0..\dump_iso\partes"
pause
