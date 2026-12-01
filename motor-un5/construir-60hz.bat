@echo off
rem Monta um SEGUNDO motor, com o patch de 60 Hz (NTSC) do NUN5-Recomp, em build-60hz\.
rem O motor normal (build\, launcher) nao muda. Rode antes o construir.bat: este script usa
rem as ferramentas, os dados extraidos da ISO e os programas VU1 que ele preparou.
rem Ajustes de codigo: mods\codigo.txt (os de sempre) + mods\60hz\codigo-60hz.txt.
rem Teste com gravar-sessao-60hz.bat. O andamento fica salvo em construir-60hz-log.txt.
setlocal
cd /d "%~dp0"
set "M=%~dp0"
set "F=%M%ferramentas"
set "LOG=%M%construir-60hz-log.txt"
set "STATUS=%M%build-60hz-status.txt"
rem Nada vai para o disco C: arquivos temporarios ficam em motor-un5\tmp.
set "TEMP=%~dp0tmp"
set "TMP=%~dp0tmp"
mkdir "%~dp0tmp" 2>nul
if "%~1"=="__interno" goto :interno

title Montando o motor de 60 Hz
del "%STATUS%" 2>nul
call "%~f0" __interno 2>&1 | "%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%M%espelhar-log.ps1" "%LOG%"
"%SystemRoot%\System32\findstr.exe" /b /c:"OK" "%STATUS%" >nul 2>&1
if errorlevel 1 (
  echo.
  echo FALHOU. O erro esta nas ultimas linhas acima; o log completo fica em motor-un5\construir-60hz-log.txt
  title Motor de 60 Hz FALHOU
) else (
  echo.
  echo PRONTO. Teste com gravar-sessao-60hz.bat
  title Motor de 60 Hz PRONTO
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
if not exist "%M%build-tools\eerecomp.exe" (
  echo Rode o construir.bat primeiro: ele prepara as ferramentas e os dados da ISO.
  exit /b 1
)
if not exist "%M%mods\60hz\codigo-60hz.txt" (
  echo Falta mods\60hz\codigo-60hz.txt
  exit /b 1
)
set "PATH=%F%\%LLVM%\bin;%F%\%CMAKEV%\bin;%F%;%S%;%SystemRoot%"
set "SDLCMAKE=%F%\SDL2-2.32.10\x86_64-w64-mingw32\lib\cmake\SDL2"
set "CC_FLAGS=-G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_RC_COMPILER=windres"

echo [1/3] Traduzindo o codigo do jogo com o patch de 60 Hz  %time%
mkdir "%M%generated-60hz" 2>nul
set "C60=%M%build-tools\codigo-60hz.txt"
if exist "%M%mods\codigo.txt" (
  type "%M%mods\codigo.txt" > "%C60%"
) else (
  type nul > "%C60%"
)
type "%M%mods\60hz\codigo-60hz.txt" >> "%C60%"
set CODIGO=--code-patches "%C60%"
if exist "%M%mods\sondas.txt" set CODIGO=%CODIGO% --probes "%M%mods\sondas.txt"
set "ENTRADAS=%M%entries.txt"
if exist "%M%mods\codigo-portado\*.bin" (
  copy /y "%M%mods\codigo-portado\*.bin" "%M%dados-locais\" >nul || exit /b 1
  type "%M%entries.txt" > "%M%build-tools\entries-mods.txt"
  for %%f in ("%M%mods\codigo-portado\*.txt") do type "%%f" >> "%M%build-tools\entries-mods.txt"
  set "ENTRADAS=%M%build-tools\entries-mods.txt"
)
"%M%build-tools\eerecomp.exe" "%M%dados-locais\SLES_556.05" --entries "%ENTRADAS%" --overlays "%M%dados-locais" --out "%M%generated-60hz" %CODIGO% || exit /b 1

echo [2/3] Programas VU1  %time%
set "VU=%M%build-tools\vu1"
mkdir "%VU%" 2>nul
"%M%build-tools\vurecomp.exe" --scan "%M%dados-locais\SLES_556.05" "%M%vu1-manifesto.txt" "%VU%" || exit /b 1
if exist "%M%gravacao\vu1\*.bin" copy /y "%M%gravacao\vu1\*.bin" "%VU%\" >nul
"%M%build-tools\vurecomp.exe" "%VU%" "%M%generated-60hz" || exit /b 1

echo [3/3] Compilando o motor de 60 Hz (a primeira vez demora como o construir.bat)  %time%
cmake -S "%M%ps2-web-recomp" -B "%M%build-60hz" %CC_FLAGS% -DCMAKE_EXE_LINKER_FLAGS=-static -DPS2_GENERATED="%M%generated-60hz" -DSDL2_DIR="%SDLCMAKE%" || exit /b 1
ninja -C "%M%build-60hz" ps2run || exit /b 1
copy /y "%F%\SDL2-2.32.10\x86_64-w64-mingw32\bin\SDL2.dll" "%M%build-60hz\SDL2.dll" >nul
echo OK %time%
exit /b 0
