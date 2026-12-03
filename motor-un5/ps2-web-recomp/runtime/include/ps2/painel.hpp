#pragma once

#include <cstdint>

// Ferramenta de golpes: um painel por cima da imagem do jogo (F1 abre e fecha).
// Mostra os comandos do personagem (nome, botoes, dano, alcance, avanco) e deixa mudar os
// numeros na hora, direto na ficha que esta na memoria do jogo; "Salvar" grava um patch em
// mods\ para valer nas proximas sessoes. Fechado, nao custa nada: so aberto() e lido por quadro.
//
// A janela (thread do SDL) entrega mouse, teclado e controle por estas funcoes; elas so
// guardam numa fila. O desenho acontece na apresentacao da imagem (gpu.cpp).
namespace ps2::painel {

bool aberto();
void alternar();
// Estudio de golpes (F2): a bola de acerto desenhada por cima da luta, com o painel aberto ou
// fechado (o jogo continua recebendo o controle). desenhando() = painel aberto ou bolas ligadas.
bool desenhando();
void alternar_bolas();

enum class Tecla : std::uint8_t {
    Tab, Esquerda, Direita, Cima, Baixo, PageUp, PageDown, Home, End, Enter, Escape, Backspace, Delete,
    Ctrl, Shift, Alt, A, C, V, X, Z,
};

void mouse(float x, float y);  // em pixels da janela de desenho
void mouse_botao(int botao, bool apertado);  // 0 esquerdo, 1 direito, 2 meio
void roda(float dx, float dy);
void tecla(Tecla t, bool apertada);
void texto(const char *utf8);
// botoes do controle no formato do PS2 (os mesmos bits que a janela manda para o jogo)
void controle(std::uint16_t botoes);

}
