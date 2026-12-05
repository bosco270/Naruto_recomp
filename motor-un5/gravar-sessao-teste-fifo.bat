@echo off
rem Teste de desempenho (05/12): igual ao gravar-sessao.bat, mas apresentando a imagem no modo fifo
rem (espera a tela, como o vsync) em vez de immediate. Serve para ver se o engasgo vem da entrega da imagem.
set "PS2_PRESENT=fifo"
call "%~dp0gravar-sessao.bat"
