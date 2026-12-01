@echo off
rem Ferramenta dos personagens portados: habilidades (jutsus, especial, item, retrato da selecao) e portar da custom.
powershell -NoProfile -ExecutionPolicy Bypass -STA -File "%~dp0habilidades.ps1"
