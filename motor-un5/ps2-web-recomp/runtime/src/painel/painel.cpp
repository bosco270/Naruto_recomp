#include "ps2/painel.hpp"
#include "painel_interno.hpp"

#include "ps2/memory.hpp"

#include "imgui.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

// Onde as coisas ficam na memoria do jogo (UN5 PAL), mapeado em docs/MAPA-FERRAMENTA.md:
//  0x5AC8C0 + 8*id + 4  -> ficha do personagem id
//  ficha +0x08 nome do arquivo do modelo (2kkwbod1.ccs: o codigo sao as letras 1 a 3)
//  ficha +0x28/+0x2C    -> quantidade e lista de comandos (0x54 bytes cada)
//  ficha +0x38/+0x3C    -> quantidade e lista de golpes (0x4C bytes cada)
//  ficha +0x30 / +0x40  -> copias vivas dos comandos / golpes, feitas quando a luta comeca: e delas
//                          que a luta le (foto de 01/12). Mudar so a ficha vale a partir da proxima luta.
//  comando +0x10 botao, +0x14 grupo (bit 0 chao, bit 1 ar), +0x18 comando anterior (byte baixo),
//          +0x1C direcao, +0x24 dano (fracao da vida), +0x50 primeiro golpe da sequencia
//  golpe +0x0C avanco, +0x1C tipo (0x12 = ataque), +0x20 quadros (fim<<16 | inicio),
//        +0x24 raio da esfera de acerto, +0x28 nome do osso
//  0x902D90 + 4*id      -> lista de nomes dos comandos (texto em ingles, TEXTENG)

namespace ps2::painel {
namespace {

constexpr std::uint32_t kFichas = 0x5AC8C0;
constexpr std::uint32_t kNomes = 0x902D90;
constexpr float kFatorDano = 126.0f;  // o contador do modo treino mostra o dano x 126 (teste de 01/12)

std::atomic<bool> g_aberto{false};
bool g_simbolos = false;  // fonte de simbolos do Windows achada: ○ △ □ e setas

const char *bol() { return g_simbolos ? "○" : "O"; }
const char *tri() { return g_simbolos ? "△" : "Tri"; }
const char *qua() { return g_simbolos ? "□" : "Qua"; }

struct Evento {
    enum Tipo : std::uint8_t { Mouse, Botao, Roda, TeclaE, Texto, Controle } tipo;
    float a = 0, b = 0;
    int i = 0;
    bool d = false;
    std::string s;
};
std::mutex g_mx;
std::vector<Evento> g_fila;

void por(Evento e) {
    std::lock_guard<std::mutex> trava(g_mx);
    if (g_fila.size() < 1024) g_fila.push_back(std::move(e));
}

// ---- leitura da memoria do jogo
bool na_ram(std::uint32_t a) { return a >= 0x100000u && a + 4 <= ps2::kRamSize; }
std::uint32_t r32(std::uint32_t a) { return na_ram(a) ? ps2::ld32(a) : 0; }
float rf(std::uint32_t a) {
    const std::uint32_t v = r32(a);
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}
std::string texto_em(std::uint32_t a, std::size_t max = 64) {
    std::string s;
    if (!na_ram(a)) return s;
    for (std::size_t i = 0; i < max; ++i) {
        const std::uint8_t c = ps2::ld8(a + static_cast<std::uint32_t>(i));
        if (!c) break;
        if (c < 0x20 || c > 0x7E) return {};
        s += static_cast<char>(c);
    }
    return s;
}

// ---- mudancas: o valor de antes de cada endereco mexido (por personagem)
struct Original {
    int id;
    std::uint32_t valor;
    std::uint32_t copia;  // o mesmo campo na copia viva da luta (0 = sem luta)
};
std::map<std::uint32_t, Original> g_orig;

// grava na ficha (a) e na copia viva da luta (copia), para valer na hora
void gravar32(int id, std::uint32_t a, std::uint32_t copia, std::uint32_t v) {
    if (!na_ram(a)) return;
    auto [it, novo] = g_orig.emplace(a, Original{id, ps2::ld32(a), copia});
    if (!novo && copia) it->second.copia = copia;
    ps2::st32(a, v);
    if (copia && na_ram(copia)) ps2::st32(copia, v);
}
void gravarf(int id, std::uint32_t a, std::uint32_t copia, float f) {
    std::uint32_t v;
    std::memcpy(&v, &f, 4);
    gravar32(id, a, copia, v);
}

// endereco do mesmo campo na copia viva (lista original 'base', copia 'viva')
std::uint32_t na_copia(std::uint32_t a, std::uint32_t base, std::uint32_t viva) {
    return viva && viva != base && na_ram(viva) ? viva + (a - base) : 0;
}
bool mexido(std::uint32_t a) {
    const auto it = g_orig.find(a);
    return it != g_orig.end() && it->second.valor != r32(a);
}

struct Personagem {
    int id;
    std::uint32_t ficha;
    std::string cod;
};

std::vector<Personagem> listar() {
    std::vector<Personagem> v;
    for (int id = 1; id < 128; ++id) {
        const std::uint32_t f = r32(kFichas + 8u * id + 4u);
        if (!na_ram(f)) continue;
        const std::uint32_t n = r32(f + 0x28), c = r32(f + 0x2C);
        if (n < 1 || n > 256 || !na_ram(c)) continue;
        const std::string arq = texto_em(r32(f + 0x08), 24);
        v.push_back({id, f, arq.size() >= 4 ? arq.substr(1, 3) : std::string("?")});
    }
    return v;
}

// texto dos botoes de um comando, seguindo os comandos anteriores do combo
std::string direcao(std::uint32_t d) {
    if (d & 0x0200) return g_simbolos ? "↑+" : "cima+";
    if (d & 0x0400) return g_simbolos ? "↓+" : "baixo+";
    if (d & 0x5000) return g_simbolos ? "→+" : "frente+";
    if (d & 0xA000) return g_simbolos ? "←+" : "trás+";
    return "";
}

std::string passo(std::uint32_t c) {
    const std::uint32_t in = r32(c + 0x10), d = r32(c + 0x1C);
    if (in & 0x10000) return std::string(tri()) + " " + bol();
    if (in & 0x40000) return std::string(g_simbolos ? "↑ ↑ " : "cima cima ") + bol();
    if (in & 0x80000) return std::string(g_simbolos ? "↓ ↓ " : "baixo baixo ") + bol();
    if (in & 0x7000) return direcao(d) + qua();
    if (in & 0x200) return "";  // agarrão que pegou: vem sozinho depois da tentativa
    if (in & 0x101) return direcao(d) + bol();
    if (in == 0) return "(o jogo ativa)";
    char b[24];
    std::snprintf(b, sizeof b, "(0x%X)", in);
    return b;
}

std::string botoes(std::uint32_t cmds, std::uint32_t n, std::uint32_t i, bool &no_ar) {
    std::vector<std::uint32_t> cadeia{i};
    std::uint32_t atual = i;
    // so combos e agarroes continuam um comando anterior (jutsu, ultimate e item comecam do zero)
    const auto encadeia = [&](std::uint32_t k) { return (r32(cmds + 0x54 * k + 0x10) & 0x301) != 0; };
    for (int guarda = 0; guarda < 12 && encadeia(atual); ++guarda) {
        const std::uint32_t ant = r32(cmds + 0x54 * atual + 0x18) & 0xFF;
        if (ant == 0xFF || ant >= n || ant == atual || !encadeia(ant)) break;
        cadeia.insert(cadeia.begin(), ant);
        atual = ant;
    }
    no_ar = (r32(cmds + 0x54 * cadeia.front() + 0x14) & 0x3) == 0x2;
    std::string s;
    for (std::uint32_t k : cadeia) {
        const std::string p = passo(cmds + 0x54 * k);
        if (p.empty()) continue;
        if (!s.empty()) s += "  ";
        s += p;
    }
    return s;
}

std::string tipo(std::uint32_t c) {
    const std::uint32_t in = r32(c + 0x10);
    if (in & 0x10000) return "Ultimate";
    if (in & 0xC0000) return "Jutsu";
    if (in & 0x300) return "Agarrão";
    if (in & 0x7000) return "Item";
    if (in & 0x1) return "Combo";
    if (in == 0) return "Sem botão";
    return "?";
}

std::string osso(std::uint32_t a) {
    std::string s = texto_em(a, 40);
    const auto p = s.find(' ');
    if (s.rfind("OBJ_", 0) == 0 && p != std::string::npos) s = s.substr(p + 1);
    return s;
}

// ---- animacoes carregadas na luta (01/12, foto do teste 6)
// O jogo guarda cada animacao do arquivo do personagem num registro com o nome dela
// ("ANM_pkkwpnc10", +0x2C = a animacao pronta). A lista da ficha (+0x48 nomes, +0x4C prontas) so
// diz quais o personagem usa em cada posicao; a posicao tem numero fixo (o jogo usa as primeiras
// por conta propria), entao nao se aumenta a lista: troca-se para qual animacao a posicao aponta.
// Cada animacao pronta tem em +0x08 a marca do arquivo de onde veio: so valem as do mesmo
// arquivo do personagem (a do oponente com o mesmo nome nao serve).
struct Animacao {
    std::string nome;
    std::uint32_t pronta;
};
// catalogo por marca de arquivo (cada arquivo de animacoes carregado tem a sua)
struct Catalogo {
    std::uint32_t viva = 0;
    std::map<std::uint32_t, std::vector<Animacao>> por_marca;
};
Catalogo g_cat;

const std::vector<Animacao> &catalogo(std::uint32_t viva, std::uint32_t marca) {
    if (g_cat.viva != viva) g_cat = Catalogo{viva, {}};
    auto it = g_cat.por_marca.find(marca);
    if (it != g_cat.por_marca.end()) return it->second;
    std::vector<Animacao> &lista = g_cat.por_marca[marca];
    const std::uint8_t *ram = ps2::g_ram;
    for (std::uint32_t a = 0x100000; a + 0x30 < ps2::kGuestRamSize; a += 8) {  // os registros ficam de 8 em 8
        if (ram[a] != 'A' || std::memcmp(ram + a, "ANM_", 4) != 0) continue;
        std::size_t n = 4;
        while (n < 30 && ram[a + n] > 0x20 && ram[a + n] < 0x7F) ++n;
        if (n >= 30 || ram[a + n] != 0) continue;
        const std::uint32_t pronta = r32(a + 0x2C);
        if (!na_ram(pronta) || r32(pronta + 8) != marca) continue;
        std::string nome(reinterpret_cast<const char *>(ram + a), n);
        bool repetida = false;
        for (const Animacao &x : lista) repetida |= x.nome == nome;
        if (!repetida) lista.push_back({nome, pronta});
    }
    std::sort(lista.begin(), lista.end(), [](const Animacao &x, const Animacao &y) { return x.nome < y.nome; });
    return lista;
}

const Animacao *por_pronta(const std::vector<Animacao> &lista, std::uint32_t pronta) {
    for (const Animacao &x : lista)
        if (x.pronta == pronta) return &x;
    return nullptr;
}

// o nome no executavel (texto fixo): e o que a ficha precisa para a proxima luta achar a mesma
std::uint32_t texto_fixo(const std::string &nome) {
    static std::map<std::string, std::uint32_t> cache;
    if (auto it = cache.find(nome); it != cache.end()) return it->second;
    std::uint32_t achado = 0;
    const std::uint8_t *ram = ps2::g_ram;
    for (std::uint32_t a = 0x100000; a + nome.size() + 1 < 0x700000 && !achado; a += 4)
        if (ram[a] == 'A' && std::memcmp(ram + a, nome.c_str(), nome.size() + 1) == 0) achado = a;
    cache[nome] = achado;
    return achado;
}

// prontas trocadas ao vivo: endereco na lista viva -> a de antes (para o Desfazer)
std::map<std::uint32_t, std::uint32_t> g_prontas;

// ---- salvar: mods\golpes-<cod>.patch (linhas "0": valem ao carregar o jogo)
std::string g_msg;

void salvar(const Personagem &p) {
    const char *dir = std::getenv("PS2_MODS");
    if (!dir || !*dir) {
        g_msg = "Sem pasta de mods (PS2_MODS): nada salvo.";
        return;
    }
    const std::string arq = std::string(dir) + "/golpes-" + p.cod + ".patch";
    std::map<std::uint32_t, std::uint32_t> linhas;
    if (std::FILE *f = std::fopen(arq.c_str(), "r")) {
        char buf[256];
        while (std::fgets(buf, sizeof buf, f)) {
            unsigned lugar = 0, end = 0, bytes = 0;
            unsigned long long v = 0;
            if (buf[0] != '#' && std::sscanf(buf, "%u %x %u %llx", &lugar, &end, &bytes, &v) == 4 && lugar == 0 && bytes == 4)
                linhas[end] = static_cast<std::uint32_t>(v);
        }
        std::fclose(f);
    }
    int novos = 0;
    for (const auto &[a, o] : g_orig)
        if (o.id == p.id && (o.valor != r32(a) || linhas.count(a))) {
            linhas[a] = r32(a);
            ++novos;
        }
    std::FILE *f = std::fopen(arq.c_str(), "w");
    if (!f) {
        g_msg = "Não consegui gravar " + arq;
        return;
    }
    std::fprintf(f, "# Ferramenta de golpes (F1): mudancas no personagem %s (#%d).\n", p.cod.c_str(), p.id);
    std::fprintf(f, "# Linhas 0 = valem ao carregar o jogo. Para voltar ao original, apague este arquivo.\n");
    for (const auto &[a, v] : linhas) std::fprintf(f, "0 %08x 4 %08x\n", a, v);
    std::fclose(f);
    g_msg = "Salvo: " + arq + " (" + std::to_string(linhas.size()) + " valor(es))";
    (void)novos;
}

void desfazer(int id) {
    for (auto it = g_orig.begin(); it != g_orig.end();)
        if (it->second.id == id) {
            if (na_ram(it->first)) ps2::st32(it->first, it->second.valor);
            if (it->second.copia && na_ram(it->second.copia)) ps2::st32(it->second.copia, it->second.valor);
            it = g_orig.erase(it);
        } else {
            ++it;
        }
    for (const auto &[a, v] : g_prontas)
        if (na_ram(a)) ps2::st32(a, v);
    g_prontas.clear();
    g_msg = "Valores voltaram ao que eram ao abrir o jogo.";
}

// ---- a janela
int g_sel = 70;
bool g_so_com_nome = false;

void campo_float(const char *rotulo, int id, std::uint32_t a, std::uint32_t copia, float fator, float passo_drag, float max, const char *dica) {
    float v = rf(a) * fator;
    const bool m = mexido(a);
    if (m) ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.55f, 0.35f, 0.05f, 0.9f));
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::DragFloat(rotulo, &v, passo_drag, 0.0f, max, "%.1f")) gravarf(id, a, copia, v / fator);
    if (m) ImGui::PopStyleColor();
    ImGui::SetItemTooltip("%s%s", dica, m ? "\n(mudado)" : "");
}

void coluna_animacao(int id, std::uint32_t golpe, std::uint32_t f) {
    const std::uint32_t posicao = r32(golpe) & 0xFFFF;
    const std::uint32_t nomes = r32(f + 0x48), viva = r32(f + 0x4C);
    if (posicao >= r32(f + 0x44)) return;
    const std::string nome_ficha = texto_em(r32(nomes + 4 * posicao), 40);
    if (!na_ram(viva)) {  // fora da luta: so o nome
        ImGui::TextDisabled("%s", nome_ficha.c_str());
        return;
    }
    const std::uint32_t celula = viva + 4 * posicao, atual = r32(celula);
    // a marca do arquivo vem da animacao original da posicao (mesmo depois de trocada)
    const auto orig = g_prontas.find(celula);
    const std::uint32_t marca = r32((orig != g_prontas.end() ? orig->second : atual) + 8);
    const std::vector<Animacao> &lista = catalogo(viva, marca);
    const Animacao *a = por_pronta(lista, atual);
    const std::string mostra = a ? a->nome.substr(4) : nome_ficha.substr(nome_ficha.rfind('_') + 1);
    const bool trocada = g_prontas.count(celula) != 0;
    if (trocada) ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.55f, 0.35f, 0.05f, 0.9f));
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::SetNextWindowSizeConstraints(ImVec2(300, 0), ImVec2(600, 600));
    if (ImGui::BeginCombo("##anim", mostra.c_str(), ImGuiComboFlags_HeightLarge)) {
        static char filtro[32] = "";
        if (ImGui::IsWindowAppearing()) {
            filtro[0] = 0;
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##filtro", "buscar (ex.: nrw, pnc, kca)", filtro, sizeof filtro);
        for (const Animacao &x : lista) {
            if (filtro[0] && x.nome.find(filtro) == std::string::npos) continue;
            if (ImGui::Selectable(x.nome.c_str() + 4, x.pronta == atual)) {
                g_prontas.emplace(celula, atual);
                ps2::st32(celula, x.pronta);  // vale na hora
                // e para a proxima luta: a ficha passa a pedir esse nome (texto fixo do executavel)
                if (const std::uint32_t t = texto_fixo(x.nome)) gravar32(id, nomes + 4 * posicao, 0, t);
                else g_msg = "Trocada nesta luta. " + x.nome + " não tem nome fixo no jogo: o Salvar não guarda esta troca.";
            }
        }
        ImGui::EndCombo();
    }
    if (trocada) ImGui::PopStyleColor();
    ImGui::SetItemTooltip("Animação deste golpe. Só aparecem as que estão no arquivo deste personagem\n"
                          "(golpes de outros entram pelo kit-mods\\animacao.py). Posição %u da lista.", posicao);
}

void ui() {
    static std::vector<Personagem> lista;
    static int contagem = 0;
    if (lista.empty() || ++contagem % 120 == 0) lista = listar();

    ImGui::SetNextWindowPos(ImVec2(30, 30), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(1100, 640), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.93f);
    bool aberta = true;
    if (!ImGui::Begin("Ferramenta de golpes   (F1 fecha)", &aberta)) {
        ImGui::End();
        if (!aberta) g_aberto = false;
        return;
    }
    if (!aberta) g_aberto = false;

    const Personagem *p = nullptr;
    for (const Personagem &x : lista)
        if (x.id == g_sel) p = &x;
    char prev[48];
    std::snprintf(prev, sizeof prev, p ? "#%d  %s" : "#%d", g_sel, p ? p->cod.c_str() : "");
    ImGui::SetNextItemWidth(220);
    if (ImGui::BeginCombo("Personagem", prev)) {
        for (const Personagem &x : lista) {
            char r[48];
            std::snprintf(r, sizeof r, "#%d  %s", x.id, x.cod.c_str());
            if (ImGui::Selectable(r, x.id == g_sel)) g_sel = x.id;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::Checkbox("Só os que têm nome", &g_so_com_nome);
    if (!p) {
        ImGui::TextUnformatted("Personagem não encontrado na memória.");
        ImGui::End();
        return;
    }
    ImGui::SameLine();
    if (ImGui::Button("Salvar")) salvar(*p);
    ImGui::SetItemTooltip("Grava as mudanças em mods\\golpes-%s.patch (valem nas próximas sessões).", p->cod.c_str());
    ImGui::SameLine();
    if (ImGui::Button("Desfazer")) desfazer(p->id);
    ImGui::SetItemTooltip("Volta os números deste personagem ao que eram ao abrir o jogo.");
    if (!g_msg.empty()) ImGui::TextDisabled("%s", g_msg.c_str());

    const std::uint32_t f = p->ficha, n = r32(f + 0x28), cmds = r32(f + 0x2C);
    const std::uint32_t ng = r32(f + 0x38), golpes = r32(f + 0x3C);
    const std::uint32_t cmds_vivos = r32(f + 0x30), golpes_vivos = r32(f + 0x40);
    ImGui::TextDisabled(cmds_vivos ? "Arraste os números (ou dê dois cliques para digitar): vale na hora." : "Arraste os números (ou dê dois cliques para digitar): vale na próxima luta.");
    std::uint32_t nomes = 0;
    if (p->id < 94) {
        nomes = r32(kNomes + 4u * p->id);
        if (nomes < 0x8F3D00 || nomes > 0x940000) nomes = 0;
    }

    const ImGuiTableFlags tf = ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable |
                               ImGuiTableFlags_SizingStretchProp;
    if (ImGui::BeginTable("comandos", 10, tf, ImVec2(0, 0))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 34);
        ImGui::TableSetupColumn("Nome", ImGuiTableColumnFlags_WidthStretch, 2.2f);
        ImGui::TableSetupColumn("Tipo", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Botões", ImGuiTableColumnFlags_WidthStretch, 2.6f);
        ImGui::TableSetupColumn("Dano", ImGuiTableColumnFlags_WidthStretch, 0.9f);
        ImGui::TableSetupColumn("Avanço", ImGuiTableColumnFlags_WidthStretch, 0.9f);
        ImGui::TableSetupColumn("Alcance", ImGuiTableColumnFlags_WidthStretch, 0.9f);
        ImGui::TableSetupColumn("Acerta com", ImGuiTableColumnFlags_WidthStretch, 1.3f);
        ImGui::TableSetupColumn("Quadros", ImGuiTableColumnFlags_WidthStretch, 0.8f);
        ImGui::TableSetupColumn("Animação", ImGuiTableColumnFlags_WidthStretch, 1.6f);
        ImGui::TableHeadersRow();
        for (std::uint32_t i = 0; i < n && i < 256; ++i) {
            const std::uint32_t c = cmds + 0x54 * i;
            const std::uint32_t in = r32(c + 0x10);
            std::string nome = nomes ? texto_em(r32(nomes + 4 * i)) : std::string();
            if (i == 0 && in & 0x10000 && nome.empty()) nome = "(ultimate)";
            if (in == 0 && nome.empty()) continue;
            if (g_so_com_nome && nome.empty()) continue;
            // primeiro golpe de ataque da sequencia do comando
            const std::uint32_t primeiro = r32(c + 0x50);
            const std::uint32_t fim = i + 1 < n ? r32(c + 0x54 + 0x50) : ng;
            std::uint32_t ataque = 0;
            for (std::uint32_t g = primeiro; g < fim && g < ng && g < primeiro + 16; ++g) {
                const std::uint32_t m = golpes + 0x4C * g;
                // ataque: tipo 0x12 e quadros diferentes de 0x80018001 (= sem acerto)
                if (r32(m + 0x1C) == 0x12 && r32(m + 0x20) != 0x80018001u) {
                    ataque = m;
                    break;
                }
            }
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%u", i);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(nome.c_str());
            ImGui::TableNextColumn();
            bool no_ar = false;
            const std::string b = botoes(cmds, n, i, no_ar);
            ImGui::TextUnformatted(tipo(c).c_str());
            ImGui::TableNextColumn();
            if (no_ar) ImGui::TextColored(ImVec4(0.55f, 0.75f, 1.0f, 1.0f), "no ar: %s", b.c_str());
            else ImGui::TextUnformatted(b.c_str());
            ImGui::TableNextColumn();
            campo_float("##dano", p->id, c + 0x24, na_copia(c + 0x24, cmds, cmds_vivos), kFatorDano, 0.1f, 999.0f, "Dano (como no contador do modo treino).");
            ImGui::TableNextColumn();
            if (ataque) campo_float("##avanco", p->id, ataque + 0x0C, na_copia(ataque + 0x0C, golpes, golpes_vivos), 1.0f, 1.0f, 2000.0f, "Quanto o personagem anda para frente durante o golpe.");
            else ImGui::TextDisabled("-");
            ImGui::TableNextColumn();
            if (ataque) campo_float("##raio", p->id, ataque + 0x24, na_copia(ataque + 0x24, golpes, golpes_vivos), 1.0f, 1.0f, 3000.0f, "Tamanho da bola de acerto (raio).");
            else ImGui::TextDisabled("-");
            ImGui::TableNextColumn();
            if (ataque) {
                const std::string o = osso(r32(ataque + 0x28));
                if (o.empty()) ImGui::TextDisabled("corpo");
                else ImGui::TextUnformatted(o.c_str());
                ImGui::SetItemTooltip(o.empty() ? "Acerta num ponto fixo em relação ao corpo, não preso a um osso." : "Osso do esqueleto onde fica a bola de acerto.");
            }
            ImGui::TableNextColumn();
            if (ataque) {
                const std::uint32_t q = r32(ataque + 0x20);
                if (q == 0xFFFFFFFFu) ImGui::TextUnformatted("todos");
                else if ((q & 0xFFFF) >= 0x8000) ImGui::TextDisabled("especial");
                else if ((q >> 16) >= 0x8000) ImGui::Text("%u até o fim", q & 0xFFFF);
                else ImGui::Text("%u a %u", q & 0xFFFF, q >> 16);
                ImGui::SetItemTooltip("Quadros da animação em que o golpe acerta.");
            }
            ImGui::TableNextColumn();
            if (ataque) coluna_animacao(p->id, ataque, f);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

// ---- entrada
ImGuiKey chave(Tecla t) {
    switch (t) {
    case Tecla::Tab: return ImGuiKey_Tab;
    case Tecla::Esquerda: return ImGuiKey_LeftArrow;
    case Tecla::Direita: return ImGuiKey_RightArrow;
    case Tecla::Cima: return ImGuiKey_UpArrow;
    case Tecla::Baixo: return ImGuiKey_DownArrow;
    case Tecla::PageUp: return ImGuiKey_PageUp;
    case Tecla::PageDown: return ImGuiKey_PageDown;
    case Tecla::Home: return ImGuiKey_Home;
    case Tecla::End: return ImGuiKey_End;
    case Tecla::Enter: return ImGuiKey_Enter;
    case Tecla::Escape: return ImGuiKey_Escape;
    case Tecla::Backspace: return ImGuiKey_Backspace;
    case Tecla::Delete: return ImGuiKey_Delete;
    case Tecla::Ctrl: return ImGuiMod_Ctrl;
    case Tecla::Shift: return ImGuiMod_Shift;
    case Tecla::Alt: return ImGuiMod_Alt;
    case Tecla::A: return ImGuiKey_A;
    case Tecla::C: return ImGuiKey_C;
    case Tecla::V: return ImGuiKey_V;
    case Tecla::X: return ImGuiKey_X;
    case Tecla::Z: return ImGuiKey_Z;
    }
    return ImGuiKey_None;
}

// bits do controle do PS2 (os mesmos da janela) -> teclas de controle da ImGui
constexpr std::pair<std::uint16_t, ImGuiKey> kControle[] = {
    {1u << 4, ImGuiKey_GamepadDpadUp},     {1u << 6, ImGuiKey_GamepadDpadDown},   {1u << 7, ImGuiKey_GamepadDpadLeft},
    {1u << 5, ImGuiKey_GamepadDpadRight},  {1u << 14, ImGuiKey_GamepadFaceDown},  {1u << 13, ImGuiKey_GamepadFaceRight},
    {1u << 15, ImGuiKey_GamepadFaceLeft},  {1u << 12, ImGuiKey_GamepadFaceUp},    {1u << 10, ImGuiKey_GamepadL1},
    {1u << 11, ImGuiKey_GamepadR1},        {1u << 8, ImGuiKey_GamepadL2},         {1u << 9, ImGuiKey_GamepadR2},
    {1u << 3, ImGuiKey_GamepadStart},      {1u << 0, ImGuiKey_GamepadBack},
};
std::uint16_t g_controle = 0;

} // namespace

bool aberto() { return g_aberto.load(std::memory_order_relaxed); }

void alternar() {
    const bool novo = !g_aberto.load();
    g_aberto = novo;
    if (!novo) por({Evento::Controle, 0, 0, 0, false, {}});
}

void mouse(float x, float y) {
    if (aberto()) por({Evento::Mouse, x, y, 0, false, {}});
}
void mouse_botao(int botao, bool apertado) {
    if (aberto()) por({Evento::Botao, 0, 0, botao, apertado, {}});
}
void roda(float dx, float dy) {
    if (aberto()) por({Evento::Roda, dx, dy, 0, false, {}});
}
void tecla(Tecla t, bool apertada) {
    if (aberto()) por({Evento::TeclaE, 0, 0, static_cast<int>(t), apertada, {}});
}
void texto(const char *utf8) {
    if (aberto() && utf8) por({Evento::Texto, 0, 0, 0, false, utf8});
}
void controle(std::uint16_t botoes_ps2) {
    if (aberto()) por({Evento::Controle, 0, 0, botoes_ps2, false, {}});
}

void garantir_contexto() {
    if (ImGui::GetCurrentContext()) return;
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;  // nada de imgui.ini pela pasta
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    io.BackendPlatformName = "ps2-painel";
    io.BackendRendererName = "ps2-painel-wgpu";
    io.MouseDrawCursor = true;  // em tela cheia o cursor do sistema fica escondido
    ImGui::StyleColorsDark();
    ImGuiStyle &st = ImGui::GetStyle();
    st.WindowRounding = 6.0f;
    st.FrameRounding = 4.0f;
    st.ScaleAllSizes(1.3f);
    // fonte do Windows com acentos; sem ela, a fonte embutida (sem acentos) maior
    static const char *kFontes[] = {"C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf",
                                    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"};
    static const ImWchar kFaixas[] = {0x0020, 0x00FF, 0};
    static const ImWchar kSimbolos[] = {0x2190, 0x2193, 0x25A1, 0x25A1, 0x25B3, 0x25B3, 0x25CB, 0x25CB, 0};
    ImFont *fonte = nullptr;
    for (const char *arq : kFontes)
        if (std::FILE *t = std::fopen(arq, "rb")) {
            std::fclose(t);
            fonte = io.Fonts->AddFontFromFileTTF(arq, 21.0f, nullptr, kFaixas);
            if (fonte) break;
        }
    if (fonte)
        for (const char *arq : {"C:/Windows/Fonts/seguisym.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"})
            if (std::FILE *t = std::fopen(arq, "rb")) {
                std::fclose(t);
                ImFontConfig junta;
                junta.MergeMode = true;
                if (io.Fonts->AddFontFromFileTTF(arq, 21.0f, &junta, kSimbolos)) {
                    g_simbolos = true;
                    break;
                }
            }
    if (!fonte) {
        ImFontConfig cfg;
        cfg.SizePixels = 20.0f;
        io.Fonts->AddFontDefault(&cfg);
    }
}

ImDrawData *quadro(float w, float h) {
    garantir_contexto();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(w, h);
    using relogio = std::chrono::steady_clock;
    static relogio::time_point antes = relogio::now();
    const relogio::time_point agora = relogio::now();
    io.DeltaTime = std::max(1e-4f, std::chrono::duration<float>(agora - antes).count());
    antes = agora;

    std::vector<Evento> fila;
    {
        std::lock_guard<std::mutex> trava(g_mx);
        fila.swap(g_fila);
    }
    for (const Evento &e : fila) switch (e.tipo) {
        case Evento::Mouse: io.AddMousePosEvent(e.a, e.b); break;
        case Evento::Botao: io.AddMouseButtonEvent(e.i, e.d); break;
        case Evento::Roda: io.AddMouseWheelEvent(e.a, e.b); break;
        case Evento::TeclaE: io.AddKeyEvent(chave(static_cast<Tecla>(e.i)), e.d); break;
        case Evento::Texto: io.AddInputCharactersUTF8(e.s.c_str()); break;
        case Evento::Controle: {
            const std::uint16_t novo = static_cast<std::uint16_t>(e.i);
            for (const auto &[bit, k] : kControle)
                if ((novo ^ g_controle) & bit) io.AddKeyEvent(k, (novo & bit) != 0);
            g_controle = novo;
            break;
        }
        }

    ImGui::NewFrame();
    ui();
    ImGui::Render();
    return ImGui::GetDrawData();
}

}
