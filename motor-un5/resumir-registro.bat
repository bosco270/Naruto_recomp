@echo off
rem Resume um registro de sessao grande (gravacao\sessao-*.log) num arquivo .resumo.txt
rem ao lado dele: mensagens que mais se repetem, o comeco e o fim.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\resumir-registro.ps1" %*
pause
