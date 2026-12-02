@echo off
rem Abre o jogo direto (sem o launcher) gravando os programas VU1 e o codigo que faltar.
rem Jogue lutas com varios personagens, cenarios e especiais. Feche a janela para terminar.
setlocal
cd /d "%~dp0"
set "M=%~dp0"
set "G=%M%gravacao"
mkdir "%G%\vu1" 2>nul
if not exist "%M%build\SDL2.dll" copy /y "%M%ferramentas\SDL2-2.32.10\x86_64-w64-mingw32\bin\SDL2.dll" "%M%build\SDL2.dll" >nul
rem Cartao de memoria UNICO, o mesmo do launcher (saves valem nos dois).
rem Na primeira vez, aproveita o cartao antigo de motor-un5\gravacao.
set "MC=%M%..\Windows\build\dados-usuario\Games\europe-sles-55605"
mkdir "%MC%" 2>nul
if not exist "%MC%\memory-card.ps2" if exist "%G%\memory-card.ps2" copy /y "%G%\memory-card.ps2" "%MC%\memory-card.ps2" >nul
set "ISO=%M%..\dump_iso\Naruto Shippuden - Ultimate Ninja 5 (Europe) (En,Fr,De,Es,It).iso"
set "PS2_VU_RECORD=%G%\vu1"
rem registra as trocas de modo de video (leve; PS2_TRACE_TRX registra tambem as transferencias, pesado)
set "PS2_TRACE_DISPLAY=1"
rem Nada vai para o disco C: arquivos temporarios ficam em motor-un5\tmp.
set "TEMP=%~dp0tmp"
set "TMP=%~dp0tmp"
mkdir "%~dp0tmp" 2>nul
rem resolucao interna: 1 a 6 (3 = Full HD, padrao; 6 = 4K, pesado demais por enquanto)
if not defined PS2_SCALE set "PS2_SCALE=3"
rem pasta de mods (arquivos que substituem ou se juntam aos do DATA.CVM; fora do Git)
if not defined PS2_MODS if exist "%M%mods" set "PS2_MODS=%M%mods"
rem ajustes de memoria dos mods (mods\*.patch), como a vaga do Kakashi classico
rem laboratorio de golpes (mods\laboratorio.txt): monta os arquivos de animacao com golpes de outros
rem (o painel F1 tambem monta com o jogo aberto, pela variavel PS2_LAB)
if defined PS2_MODS call :laboratorio
set "PATCHES="
if defined PS2_MODS for %%p in ("%PS2_MODS%\*.patch") do call set PATCHES=%%PATCHES%% --patches "%%~fp"
rem tela 16:9 (tela-16x9.txt, do NUN5-Recomp): FOV da camera + imagem esticada
if exist "%M%tela-16x9.txt" set PATCHES=%PATCHES% --widescreen --patches "%M%tela-16x9.txt"
set "LOG=%G%\sessao-%date:~-4%%date:~3,2%%date:~0,2%-%time:~0,2%%time:~3,2%.log"
set "LOG=%LOG: =0%"
echo Gravando... feche a janela do jogo para terminar. Log: %LOG%
"%M%build\ps2run.exe" "%M%dados-locais\SLES_556.05" --disc "%ISO%" --pal --fullscreen %PATCHES% --memcard "%MC%\memory-card.ps2" --misses "%G%\missing-code.txt" > "%LOG%" 2>&1
echo.
echo Sessao encerrada. Programas VU1 gravados:
dir /b "%G%\vu1" | find /c /v ""
if exist "%G%\missing-code.txt" echo ATENCAO: o jogo achou codigo faltando (gravado em missing-code.txt)
pause
exit /b

:laboratorio
set "PY="
for /d %%d in ("%LOCALAPPDATA%\Python\pythoncore-*") do if exist "%%~d\python.exe" set "PY="%%~d\python.exe""
if not defined PY for /d %%d in ("%LOCALAPPDATA%\Programs\Python\Python3*") do if exist "%%~d\python.exe" set "PY="%%~d\python.exe""
if not defined PY where py >nul 2>nul && set "PY=py -3"
if not defined PY (
  echo [laboratorio] Python nao encontrado: a receita mods\laboratorio.txt ficou de fora.
  exit /b 0
)
set "PS2_LAB=%PY% "%M%..\kit-mods\laboratorio.py" "%PS2_MODS%" "%ISO%""
%PY% "%M%..\kit-mods\laboratorio.py" "%PS2_MODS%" "%ISO%"
exit /b 0
