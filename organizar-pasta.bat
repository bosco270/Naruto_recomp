@echo off
rem Faxina de 01/12/2026: MOVE para _descartado\2026-12-01 o que nao usamos mais.
rem Nada e apagado. Depois de conferir, apague a pasta _descartado\2026-12-01 quando quiser.
rem Tudo que sai daqui ja fica fora do GitHub (.gitignore); a faxina e so para liberar espaco
rem e deixar as pastas mais faceis de ler.
setlocal
cd /d "%~dp0"
set "D=%~dp0_descartado\2026-12-01"
mkdir "%D%" 2>nul
set /a N=0

rem --- motor-un5\gravacao: registros de 24/11 a 28/11 (investigacoes ja resolvidas: sombra,
rem     60 Hz, Naruto UN4, Kakashi classico) e as duas copias de memoria de 24/11 (36 MB cada).
rem     Ficam os de 29/11 (Iruka funcionando, referencia) e os de hoje (Tobi).
call :mover "motor-un5\gravacao" "sessao-20261124-*"
call :mover "motor-un5\gravacao" "sessao-20261125-*"
call :mover "motor-un5\gravacao" "sessao-20261127-*"
call :mover "motor-un5\gravacao" "sessao-20261128-*"
call :mover "motor-un5\gravacao" "sessao-60hz-*"
call :mover "motor-un5\gravacao" "memoria-*.bin"

rem --- motor-un5\mods: sobras de ports antigos (o relatorio de cada port agora fica no log da janela)
call :mover "motor-un5\mods" "codigo-portado-relatorio-irk.log"
call :mover "motor-un5\mods" "codigo-portado-relatorio-nr4.log"
call :mover "motor-un5\mods" "iruka-especial.patch"
call :pasta "motor-un5\mods" "portado-tob"

rem --- relatos: quadros capturados para o bug da sombra (resolvido em 22/11), cerca de 260 MB
call :pasta "relatos" "captura"
call :pasta "relatos" "captura-sombra"

rem --- pastas vazias e caches do Python (sao refeitos sozinhos)
call :pasta "motor-un5" "tmp"
call :pasta "kit-mods" "__pycache__"
call :pasta "scripts" "__pycache__"

echo.
echo Pronto: %N% item(ns) movido(s) para _descartado\2026-12-01
echo Confira e apague essa pasta quando quiser.
pause
exit /b 0

:mover
if not exist "%~1\%~2" exit /b 0
mkdir "%D%\%~1" 2>nul
for %%f in ("%~1\%~2") do (
  move /y "%%~ff" "%D%\%~1\" >nul && ( echo movido: %~1\%%~nxf & set /a N+=1 )
)
exit /b 0

:pasta
if not exist "%~1\%~2\" exit /b 0
mkdir "%D%\%~1" 2>nul
if exist "%D%\%~1\%~2" ( echo ja existe em _descartado: %~1\%~2 & exit /b 0 )
move "%~1\%~2" "%D%\%~1\" >nul && ( echo movido: %~1\%~2 & set /a N+=1 )
exit /b 0
