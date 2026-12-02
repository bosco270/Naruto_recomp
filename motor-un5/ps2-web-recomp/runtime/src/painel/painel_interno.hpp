#pragma once

// Uso interno: o desenho (gs/gpu/painel_gpu.cpp) pede o quadro do painel.
struct ImDrawData;

namespace ps2::painel {

// Cria o contexto da Dear ImGui na primeira vez (fonte, estilo, controle).
void garantir_contexto();
// Consome a fila de entrada, monta a interface e devolve o que desenhar (w x h em pixels).
ImDrawData *quadro(float w, float h);

}
