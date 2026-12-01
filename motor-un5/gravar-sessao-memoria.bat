@echo off
rem Como o gravar-sessao.bat, mas ao fechar o jogo grava a memoria do PS2 (EE + IOP + SPU, ~36 MB)
rem em gravacao\memoria-HORA.bin (um arquivo novo a cada vez). Usado para estudar o jogo,
rem por exemplo a grade da selecao de personagens. Fica fora do Git.
setlocal
set "HORA=%time:~0,2%%time:~3,2%%time:~6,2%"
set "HORA=%HORA: =0%"
set "PS2_DUMP=%~dp0gravacao\memoria-%HORA%.bin"
echo A memoria vai para %PS2_DUMP% quando voce fechar o jogo.
call "%~dp0gravar-sessao.bat"
