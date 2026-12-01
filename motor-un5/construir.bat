@echo off
rem Monta o Ultimate Ninja 5 nativo a partir da SUA ISO (pasta dump_iso).
rem Etapas: ferramentas, launcher, tradutor, extracao da ISO, traducao + VU1, motor, catalogo.
rem E incremental: rodar de novo so refaz o que mudou.
rem O andamento aparece nesta janela e fica salvo em construir-log.txt.
setlocal
cd /d "%~dp0"
set "M=%~dp0"
set "F=%M%ferramentas"
set "LOG=%M%construir-log.txt"
set "STATUS=%M%build-status.txt"
rem Nada vai para o disco C: arquivos temporarios ficam em motor-un5\tmp.
set "TEMP=%~dp0tmp"
set "TMP=%~dp0tmp"
mkdir "%~dp0tmp" 2>nul
if "%~1"=="__interno" goto :interno

title Montando o Naruto UN5 nativo
echo Montando o jogo. O andamento aparece aqui e fica salvo em motor-un5\construir-log.txt
echo.
del "%STATUS%" 2>nul
call "%~f0" __interno 2>&1 | "%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%M%espelhar-log.ps1" "%LOG%"
"%SystemRoot%\System32\findstr.exe" /b /c:"OK" "%STATUS%" >nul 2>&1
if errorlevel 1 (
  echo.
  echo FALHOU. O erro esta nas ultimas linhas acima; o log completo fica em motor-un5\construir-log.txt
  title Montagem FALHOU
) else (
  echo.
  echo PRONTO. Abra Windows\build\NarutoLauncher.exe
  title Montagem PRONTA
)
pause
exit /b

:interno
call :main
if errorlevel 1 (
  > "%STATUS%" echo FALHOU
) else (
  > "%STATUS%" echo OK
)
echo FIM %date% %time%
exit /b 0

:main
set "S=%SystemRoot%\System32"
set "LLVM=llvm-mingw-20251104-ucrt-x86_64"
set "CMAKEV=cmake-3.31.6-windows-x86_64"

echo [1/7] Ferramentas  %time%
mkdir "%F%\dl" 2>nul
call :baixar "https://github.com/mstorsjo/llvm-mingw/releases/download/20251104/%LLVM%.zip" "%LLVM%.zip" || exit /b 1
call :baixar "https://github.com/Kitware/CMake/releases/download/v3.31.6/%CMAKEV%.zip" "%CMAKEV%.zip" || exit /b 1
call :baixar "https://github.com/ninja-build/ninja/releases/download/v1.12.1/ninja-win.zip" "ninja-win.zip" || exit /b 1
call :baixar "https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-devel-2.32.10-mingw.tar.gz" "SDL2-devel-2.32.10-mingw.tar.gz" || exit /b 1
call :baixar "https://github.com/gfx-rs/wgpu-native/releases/download/v29.0.1.1/wgpu-windows-x86_64-gnu-release.zip" "wgpu-windows-x86_64-gnu-release.zip" || exit /b 1
if not exist "%F%\%LLVM%\bin\clang++.exe" "%S%\tar.exe" -xf "%F%\dl\%LLVM%.zip" -C "%F%" || exit /b 1
if not exist "%F%\%CMAKEV%\bin\cmake.exe" "%S%\tar.exe" -xf "%F%\dl\%CMAKEV%.zip" -C "%F%" || exit /b 1
if not exist "%F%\ninja.exe" "%S%\tar.exe" -xf "%F%\dl\ninja-win.zip" -C "%F%" || exit /b 1
if not exist "%F%\SDL2-2.32.10" "%S%\tar.exe" -xzf "%F%\dl\SDL2-devel-2.32.10-mingw.tar.gz" -C "%F%" || exit /b 1
set "W=%M%ps2-web-recomp\third_party\wgpu-native"
if not exist "%W%\lib\libwgpu_native.a" (
  mkdir "%W%" 2>nul
  "%S%\tar.exe" -xf "%F%\dl\wgpu-windows-x86_64-gnu-release.zip" -C "%W%" || exit /b 1
)
set "PATH=%F%\%LLVM%\bin;%F%\%CMAKEV%\bin;%F%;%S%;%SystemRoot%"
set "SDLCMAKE=%F%\SDL2-2.32.10\x86_64-w64-mingw32\lib\cmake\SDL2"
set "CC_FLAGS=-G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_RC_COMPILER=windres"
clang++ --version
echo nucleos: %NUMBER_OF_PROCESSORS%

echo [2/7] Launcher  %time%
cmake -S "%M%..\Windows" -B "%M%build-launcher" %CC_FLAGS% || exit /b 1
ninja -C "%M%build-launcher" NarutoLauncher NarutoLauncherCli || exit /b 1
mkdir "%M%..\Windows\build" 2>nul
copy /y "%M%build-launcher\NarutoLauncher.exe" "%M%..\Windows\build\NarutoLauncher.exe" || exit /b 1
copy /y "%M%build-launcher\NarutoLauncherCli.exe" "%M%..\Windows\build\NarutoLauncherCli.exe" || exit /b 1

echo [3/7] Tradutor (eerecomp e vurecomp)  %time%
cmake -S "%M%ps2-web-recomp" -B "%M%build-tools" %CC_FLAGS% -DCMAKE_EXE_LINKER_FLAGS=-static -DSDL2_DIR="%SDLCMAKE%" || exit /b 1
ninja -C "%M%build-tools" eerecomp vurecomp || exit /b 1

echo [4/7] Extraindo da ISO  %time%
set "ISO="
for %%i in ("%M%..\dump_iso\*.iso") do set "ISO=%%~fi"
if not defined ISO (
  echo Nenhuma ISO em dump_iso\. Coloque la a ISO europeia SLES-55605 da sua copia do jogo.
  exit /b 1
)
echo ISO: %ISO%
echo Conferindo a ISO (SHA-256 de alguns GB): pode levar uns 30 segundos sem mostrar nada...
rem O Master Mode (ADV.BIN) fica de fora: o foco do projeto e o modo batalha.
"%M%..\Windows\build\NarutoLauncherCli.exe" --extract-game "%ISO%" "%M%dados-locais" --skip ADV.BIN > "%M%build-tools\jogo.json" || exit /b 1
type "%M%build-tools\jogo.json"

echo [5/7] Traduzindo o codigo do jogo  %time%
mkdir "%M%generated" 2>nul
rem Ajustes de codigo dos mods (mods\codigo.txt): trocam instrucoes antes da traducao.
set "CODIGO="
if exist "%M%mods\codigo.txt" set CODIGO=--code-patches "%M%mods\codigo.txt"
rem Sondas (mods\sondas.txt, um endereco por linha): o registro mostra cada chamada dessas funcoes.
if exist "%M%mods\sondas.txt" set CODIGO=%CODIGO% --probes "%M%mods\sondas.txt"
rem Codigo de personagens portados (mods\codigo-portado, feito pelo kit-mods\portar_codigo.py):
rem cada <endereco>_<nome>.bin entra como uma janela de codigo do jogo, e o .txt dela diz onde
rem comecam as funcoes.
set "ENTRADAS=%M%entries.txt"
if exist "%M%mods\codigo-portado\*.bin" (
  copy /y "%M%mods\codigo-portado\*.bin" "%M%dados-locais\" >nul || exit /b 1
  type "%M%entries.txt" > "%M%build-tools\entries-mods.txt"
  for %%f in ("%M%mods\codigo-portado\*.txt") do type "%%f" >> "%M%build-tools\entries-mods.txt"
  set "ENTRADAS=%M%build-tools\entries-mods.txt"
  echo Codigo portado: mods\codigo-portado
)
"%M%build-tools\eerecomp.exe" "%M%dados-locais\SLES_556.05" --entries "%ENTRADAS%" --overlays "%M%dados-locais" --out "%M%generated" %CODIGO% || exit /b 1
rem VU1: os 63 programas do jogo saem direto do executavel (vu1-manifesto.txt, trazido do
rem NUN5-Recomp), sem precisar jogar para grava-los; os gravados em sessao entram junto.
set "VU=%M%build-tools\vu1"
mkdir "%VU%" 2>nul
"%M%build-tools\vurecomp.exe" --scan "%M%dados-locais\SLES_556.05" "%M%vu1-manifesto.txt" "%VU%" || exit /b 1
if exist "%M%gravacao\vu1\*.bin" copy /y "%M%gravacao\vu1\*.bin" "%VU%\" >nul
"%M%build-tools\vurecomp.exe" "%VU%" "%M%generated" || exit /b 1

echo [6/7] Compilando o motor  %time%
cmake -S "%M%ps2-web-recomp" -B "%M%build" %CC_FLAGS% -DCMAKE_EXE_LINKER_FLAGS=-static -DPS2_GENERATED="%M%generated" -DSDL2_DIR="%SDLCMAKE%" || exit /b 1
ninja -C "%M%build" ps2run || exit /b 1

echo [7/7] Instalando no launcher  %time%
set "E=%M%..\Windows\build\Resources\Engines\europe-sles-55605"
mkdir "%E%" 2>nul
copy /y "%M%build\ps2run.exe" "%E%\ps2run.exe" || exit /b 1
copy /y "%F%\SDL2-2.32.10\x86_64-w64-mingw32\bin\SDL2.dll" "%E%\SDL2.dll" || exit /b 1
copy /y "%F%\SDL2-2.32.10\x86_64-w64-mingw32\bin\SDL2.dll" "%M%build\SDL2.dll" >nul
rem Tela 16:9 (tela-16x9.txt): o launcher liga o widescreen quando este arquivo existe.
copy /y "%M%tela-16x9.txt" "%M%..\Windows\build\Resources\tela-16x9.txt" >nul || exit /b 1
"%S%\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%M%catalogo.ps1" || exit /b 1
echo OK %time%
exit /b 0

:baixar
if exist "%F%\dl\%~2" exit /b 0
echo Baixando %~2 ...
"%S%\curl.exe" -fsSL --retry 3 -o "%F%\dl\%~2.part" "%~1" || exit /b 1
move /y "%F%\dl\%~2.part" "%F%\dl\%~2" >nul
exit /b 0
