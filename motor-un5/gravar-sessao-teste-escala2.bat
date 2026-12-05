@echo off
rem Teste de desempenho (05/12): igual ao gravar-sessao.bat, mas com resolucao interna 2 (em vez de 3 = Full HD).
rem Serve para saber se as quedas nos cenarios pesados vem da placa de video.
set "PS2_SCALE=2"
call "%~dp0gravar-sessao.bat"
