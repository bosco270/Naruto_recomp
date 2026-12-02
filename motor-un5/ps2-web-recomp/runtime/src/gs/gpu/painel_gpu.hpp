#pragma once

#include <webgpu/webgpu.h>

#include <cstdint>

namespace ps2::gs::gpu {

// Desenha a ferramenta de golpes por cima da imagem ja apresentada (alvo), no mesmo encoder.
void painel_desenhar(WGPUDevice dev, WGPUQueue fila, WGPUCommandEncoder enc, WGPUTextureView alvo, WGPUTextureFormat formato,
                     std::uint32_t largura, std::uint32_t altura);

}
