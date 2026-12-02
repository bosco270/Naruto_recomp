// Desenho da ferramenta de golpes (Dear ImGui) por cima da imagem do jogo, no mesmo passo de
// apresentacao do gpu.cpp. So roda com o painel aberto.
#include "painel_gpu.hpp"

#include "../../painel/painel_interno.hpp"

#include "imgui.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace ps2::gs::gpu {
namespace {

constexpr const char *kShader = R"(
struct Tela { escala: vec2<f32>, desloca: vec2<f32> };
@group(0) @binding(0) var<uniform> tela: Tela;
@group(0) @binding(1) var amostra: sampler;
@group(0) @binding(2) var fonte: texture_2d<f32>;

struct Saida { @builtin(position) pos: vec4<f32>, @location(0) uv: vec2<f32>, @location(1) cor: vec4<f32> };

@vertex fn vs(@location(0) pos: vec2<f32>, @location(1) uv: vec2<f32>, @location(2) cor: vec4<f32>) -> Saida {
    var s: Saida;
    s.pos = vec4<f32>(pos * tela.escala + tela.desloca, 0.0, 1.0);
    s.uv = uv;
    s.cor = cor;
    return s;
}

@fragment fn fs(e: Saida) -> @location(0) vec4<f32> {
    return e.cor * textureSample(fonte, amostra, e.uv);
}
)";

WGPUDevice g_dev = nullptr;
WGPUTextureFormat g_formato = WGPUTextureFormat_Undefined;
WGPURenderPipeline g_pipe = nullptr;
WGPUBindGroup g_grupo = nullptr;
WGPUBuffer g_tela = nullptr, g_vert = nullptr, g_ind = nullptr;
std::uint64_t g_vert_tam = 0, g_ind_tam = 0;
WGPUTexture g_fonte = nullptr;
WGPUTextureView g_fonte_vista = nullptr;
WGPUSampler g_amostra = nullptr;
std::vector<std::uint8_t> g_vbuf, g_ibuf;

WGPUStringView sv(const char *s) { return WGPUStringView{s, WGPU_STRLEN}; }

WGPUBuffer buffer(std::uint64_t tam, WGPUBufferUsage uso) {
    WGPUBufferDescriptor d = WGPU_BUFFER_DESCRIPTOR_INIT;
    d.size = tam;
    d.usage = uso;
    return wgpuDeviceCreateBuffer(g_dev, &d);
}

bool preparar(WGPUDevice dev, WGPUQueue fila, WGPUTextureFormat formato) {
    if (g_pipe && g_dev == dev && g_formato == formato) return true;
    g_dev = dev;
    g_formato = formato;
    ps2::painel::garantir_contexto();

    // fonte
    ImGuiIO &io = ImGui::GetIO();
    unsigned char *px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
    td.dimension = WGPUTextureDimension_2D;
    td.size = WGPUExtent3D{static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), 1};
    td.format = WGPUTextureFormat_RGBA8Unorm;
    td.mipLevelCount = 1;
    td.sampleCount = 1;
    g_fonte = wgpuDeviceCreateTexture(dev, &td);
    WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    dst.texture = g_fonte;
    WGPUTexelCopyBufferLayout lay = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
    lay.bytesPerRow = static_cast<std::uint32_t>(w) * 4;
    lay.rowsPerImage = static_cast<std::uint32_t>(h);
    wgpuQueueWriteTexture(fila, &dst, px, static_cast<std::size_t>(w) * h * 4, &lay, &td.size);
    g_fonte_vista = wgpuTextureCreateView(g_fonte, nullptr);
    io.Fonts->SetTexID(static_cast<ImTextureID>(1));
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
    WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sd.minFilter = WGPUFilterMode_Linear;
    sd.magFilter = WGPUFilterMode_Linear;
    g_amostra = wgpuDeviceCreateSampler(dev, &sd);
    g_tela = buffer(16, WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);

    // pipeline
    WGPUShaderSourceWGSL src = WGPU_SHADER_SOURCE_WGSL_INIT;
    src.code = sv(kShader);
    WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    md.nextInChain = &src.chain;
    WGPUShaderModule mod = wgpuDeviceCreateShaderModule(dev, &md);

    WGPUBindGroupLayoutEntry le[3] = {WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT, WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT, WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT};
    le[0].binding = 0;
    le[0].visibility = WGPUShaderStage_Vertex;
    le[0].buffer.type = WGPUBufferBindingType_Uniform;
    le[1].binding = 1;
    le[1].visibility = WGPUShaderStage_Fragment;
    le[1].sampler.type = WGPUSamplerBindingType_Filtering;
    le[2].binding = 2;
    le[2].visibility = WGPUShaderStage_Fragment;
    le[2].texture.sampleType = WGPUTextureSampleType_Float;
    le[2].texture.viewDimension = WGPUTextureViewDimension_2D;
    WGPUBindGroupLayoutDescriptor ld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    ld.entryCount = 3;
    ld.entries = le;
    WGPUBindGroupLayout bgl = wgpuDeviceCreateBindGroupLayout(dev, &ld);
    WGPUPipelineLayoutDescriptor pld = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    pld.bindGroupLayoutCount = 1;
    pld.bindGroupLayouts = &bgl;
    WGPUPipelineLayout pl = wgpuDeviceCreatePipelineLayout(dev, &pld);

    WGPUVertexAttribute at[3] = {WGPU_VERTEX_ATTRIBUTE_INIT, WGPU_VERTEX_ATTRIBUTE_INIT, WGPU_VERTEX_ATTRIBUTE_INIT};
    at[0].format = WGPUVertexFormat_Float32x2;
    at[0].offset = offsetof(ImDrawVert, pos);
    at[0].shaderLocation = 0;
    at[1].format = WGPUVertexFormat_Float32x2;
    at[1].offset = offsetof(ImDrawVert, uv);
    at[1].shaderLocation = 1;
    at[2].format = WGPUVertexFormat_Unorm8x4;
    at[2].offset = offsetof(ImDrawVert, col);
    at[2].shaderLocation = 2;
    WGPUVertexBufferLayout vbl = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
    vbl.stepMode = WGPUVertexStepMode_Vertex;
    vbl.arrayStride = sizeof(ImDrawVert);
    vbl.attributeCount = 3;
    vbl.attributes = at;

    WGPUBlendState blend = WGPU_BLEND_STATE_INIT;
    blend.color.operation = WGPUBlendOperation_Add;
    blend.color.srcFactor = WGPUBlendFactor_SrcAlpha;
    blend.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    blend.alpha.operation = WGPUBlendOperation_Add;
    blend.alpha.srcFactor = WGPUBlendFactor_One;
    blend.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    WGPUColorTargetState cor = WGPU_COLOR_TARGET_STATE_INIT;
    cor.format = formato;
    cor.blend = &blend;
    WGPUFragmentState fr = WGPU_FRAGMENT_STATE_INIT;
    fr.module = mod;
    fr.entryPoint = sv("fs");
    fr.targetCount = 1;
    fr.targets = &cor;
    WGPURenderPipelineDescriptor rd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    rd.layout = pl;
    rd.vertex.module = mod;
    rd.vertex.entryPoint = sv("vs");
    rd.vertex.bufferCount = 1;
    rd.vertex.buffers = &vbl;
    rd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    rd.primitive.cullMode = WGPUCullMode_None;
    rd.fragment = &fr;
    g_pipe = wgpuDeviceCreateRenderPipeline(dev, &rd);
    wgpuShaderModuleRelease(mod);
    wgpuPipelineLayoutRelease(pl);

    WGPUBindGroupEntry be[3] = {WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT};
    be[0].binding = 0;
    be[0].buffer = g_tela;
    be[0].size = 16;
    be[1].binding = 1;
    be[1].sampler = g_amostra;
    be[2].binding = 2;
    be[2].textureView = g_fonte_vista;
    WGPUBindGroupDescriptor bd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    bd.layout = bgl;
    bd.entryCount = 3;
    bd.entries = be;
    g_grupo = wgpuDeviceCreateBindGroup(dev, &bd);
    wgpuBindGroupLayoutRelease(bgl);
    return g_pipe != nullptr;
}

std::uint64_t alinhar4(std::uint64_t n) { return (n + 3) & ~std::uint64_t{3}; }

} // namespace

void painel_desenhar(WGPUDevice dev, WGPUQueue fila, WGPUCommandEncoder enc, WGPUTextureView alvo, WGPUTextureFormat formato, std::uint32_t largura,
                     std::uint32_t altura) {
    if (!largura || !altura || !preparar(dev, fila, formato)) return;
    ImDrawData *dd = ps2::painel::quadro(static_cast<float>(largura), static_cast<float>(altura));
    if (!dd || dd->TotalVtxCount <= 0) return;

    // junta os vertices e indices de todas as listas
    g_vbuf.resize(static_cast<std::size_t>(dd->TotalVtxCount) * sizeof(ImDrawVert));
    g_ibuf.resize(alinhar4(static_cast<std::size_t>(dd->TotalIdxCount) * sizeof(ImDrawIdx)));
    std::size_t vo = 0, io = 0;
    for (int n = 0; n < dd->CmdListsCount; ++n) {
        const ImDrawList *l = dd->CmdLists[n];
        std::memcpy(g_vbuf.data() + vo, l->VtxBuffer.Data, static_cast<std::size_t>(l->VtxBuffer.Size) * sizeof(ImDrawVert));
        std::memcpy(g_ibuf.data() + io, l->IdxBuffer.Data, static_cast<std::size_t>(l->IdxBuffer.Size) * sizeof(ImDrawIdx));
        vo += static_cast<std::size_t>(l->VtxBuffer.Size) * sizeof(ImDrawVert);
        io += static_cast<std::size_t>(l->IdxBuffer.Size) * sizeof(ImDrawIdx);
    }
    const std::uint64_t vt = alinhar4(g_vbuf.size()), it = g_ibuf.size();
    if (vt > g_vert_tam) {
        if (g_vert) wgpuBufferRelease(g_vert);
        g_vert_tam = vt + 64 * 1024;
        g_vert = buffer(g_vert_tam, WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst);
    }
    if (it > g_ind_tam) {
        if (g_ind) wgpuBufferRelease(g_ind);
        g_ind_tam = it + 32 * 1024;
        g_ind = buffer(g_ind_tam, WGPUBufferUsage_Index | WGPUBufferUsage_CopyDst);
    }
    g_vbuf.resize(vt);
    wgpuQueueWriteBuffer(fila, g_vert, 0, g_vbuf.data(), vt);
    wgpuQueueWriteBuffer(fila, g_ind, 0, g_ibuf.data(), it);
    const float L = dd->DisplayPos.x, T = dd->DisplayPos.y, W = dd->DisplaySize.x, H = dd->DisplaySize.y;
    const float tela[4] = {2.0f / W, -2.0f / H, -1.0f - L * 2.0f / W, 1.0f + T * 2.0f / H};
    wgpuQueueWriteBuffer(fila, g_tela, 0, tela, sizeof tela);

    WGPURenderPassColorAttachment c = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    c.view = alvo;
    c.loadOp = WGPULoadOp_Load;  // por cima da imagem do jogo
    c.storeOp = WGPUStoreOp_Store;
    WGPURenderPassDescriptor rpd = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rpd.colorAttachmentCount = 1;
    rpd.colorAttachments = &c;
    WGPURenderPassEncoder rp = wgpuCommandEncoderBeginRenderPass(enc, &rpd);
    wgpuRenderPassEncoderSetViewport(rp, 0, 0, static_cast<float>(largura), static_cast<float>(altura), 0, 1);
    wgpuRenderPassEncoderSetPipeline(rp, g_pipe);
    wgpuRenderPassEncoderSetBindGroup(rp, 0, g_grupo, 0, nullptr);
    wgpuRenderPassEncoderSetVertexBuffer(rp, 0, g_vert, 0, vt);
    wgpuRenderPassEncoderSetIndexBuffer(rp, g_ind, sizeof(ImDrawIdx) == 2 ? WGPUIndexFormat_Uint16 : WGPUIndexFormat_Uint32, 0, it);
    std::uint32_t vbase = 0, ibase = 0;
    for (int n = 0; n < dd->CmdListsCount; ++n) {
        const ImDrawList *l = dd->CmdLists[n];
        for (const ImDrawCmd &cmd : l->CmdBuffer) {
            if (cmd.UserCallback) continue;
            const float x0 = std::max(cmd.ClipRect.x - L, 0.0f), y0 = std::max(cmd.ClipRect.y - T, 0.0f);
            const float x1 = std::min(cmd.ClipRect.z - L, W), y1 = std::min(cmd.ClipRect.w - T, H);
            if (x1 <= x0 || y1 <= y0) continue;
            wgpuRenderPassEncoderSetScissorRect(rp, static_cast<std::uint32_t>(x0), static_cast<std::uint32_t>(y0), static_cast<std::uint32_t>(x1 - x0),
                                                static_cast<std::uint32_t>(y1 - y0));
            wgpuRenderPassEncoderDrawIndexed(rp, cmd.ElemCount, 1, ibase + cmd.IdxOffset, static_cast<std::int32_t>(vbase + cmd.VtxOffset), 0);
        }
        vbase += static_cast<std::uint32_t>(l->VtxBuffer.Size);
        ibase += static_cast<std::uint32_t>(l->IdxBuffer.Size);
    }
    wgpuRenderPassEncoderEnd(rp);
    wgpuRenderPassEncoderRelease(rp);
}

}
