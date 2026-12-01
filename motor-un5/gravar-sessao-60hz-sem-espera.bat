@echo off
rem Teste de desempenho: igual ao gravar-sessao-60hz.bat, mas a imagem vai para a tela sem esperar
rem o sincronismo do monitor (pode aparecer "tearing", uma linha de corte na imagem). Serve para
rem medir se a espera pela tela e o que derruba os quadros. Nao e o modo final.
set "PS2_PRESENT=immediate"
call "%~dp0gravar-sessao-60hz.bat"
