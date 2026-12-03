#include "ps2/painel.hpp"
#include "painel_interno.hpp"

#include "ps2/memory.hpp"
#include "../mods.hpp"
#include "ps2/system.hpp"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>
#include <map>
#include <mutex>
#include <sstream>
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
        if (arq.size() < 4) continue;  // casas vazias do jogo (sem modelo): nada para mexer
        v.push_back({id, f, arq.substr(1, 3)});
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
bool g_situacao_lida = false;  // catalogo do laboratorio (ler_situacao)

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

// ---- laboratorio: mods\laboratorio.txt ("kkw: ANM_pnrwkcn10 ...")
std::string arq_receita() {
    const char *dir = std::getenv("PS2_MODS");
    return dir && *dir ? std::string(dir) + "/laboratorio.txt" : std::string();
}
// linhas do arquivo como estao (comentarios preservados) e o que cada personagem leva
std::vector<std::string> g_rec_linhas;
std::map<std::string, std::vector<std::string>> g_receita;
bool g_rec_lida = false;
void ler_receita() {
    g_rec_linhas.clear();
    g_receita.clear();
    g_rec_lida = true;
    std::FILE *f = std::fopen(arq_receita().c_str(), "r");
    if (!f) return;
    char buf[1024];
    while (std::fgets(buf, sizeof buf, f)) {
        std::string l(buf);
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
        g_rec_linhas.push_back(l);
        const std::string sem = l.substr(0, l.find('#'));
        const auto dp = sem.find(':');
        if (dp == std::string::npos || dp != 3) continue;
        std::string cod = sem.substr(0, 3), resto = sem.substr(4), nome;
        for (char ch : resto + " ") {
            if (ch == ' ' || ch == '\t') {
                if (!nome.empty()) g_receita[cod].push_back(nome);
                nome.clear();
            } else {
                nome += ch;
            }
        }
    }
    std::fclose(f);
}
void gravar_receita(const std::string &cod) {
    std::vector<std::string> saida;
    bool feito = false;
    for (const std::string &l : g_rec_linhas) {
        if (l.size() >= 4 && l.compare(0, 3, cod) == 0 && l[3] == ':') {
            if (feito) continue;
            feito = true;
            if (g_receita[cod].empty()) continue;
            std::string nova = cod + ":";
            for (const std::string &n : g_receita[cod]) nova += " " + n;
            saida.push_back(nova);
        } else {
            saida.push_back(l);
        }
    }
    if (!feito && !g_receita[cod].empty()) {
        std::string nova = cod + ":";
        for (const std::string &n : g_receita[cod]) nova += " " + n;
        saida.push_back(nova);
    }
    std::FILE *f = std::fopen(arq_receita().c_str(), "w");
    if (!f) {
        g_msg = "Não consegui gravar " + arq_receita();
        return;
    }
    for (const std::string &l : saida) std::fprintf(f, "%s\n", l.c_str());
    std::fclose(f);
    g_rec_linhas = saida;
    g_msg = "Receita gravada.";
}

// ---- avisos da ultima montagem (mods\laboratorio-avisos.txt)
std::vector<std::string> g_avisos;
bool g_avisos_lidos = false;
void mostrar_avisos(const std::string &cod) {
    if (!g_avisos_lidos) {
        g_avisos_lidos = true;
        g_avisos.clear();
        const std::string r = arq_receita();
        if (r.size() > 15)
            if (std::FILE *f = std::fopen((r.substr(0, r.size() - 15) + "laboratorio-avisos.txt").c_str(), "r")) {
                char l[256];
                while (std::fgets(l, sizeof l, f)) g_avisos.emplace_back(l);
                std::fclose(f);
            }
    }
    for (const std::string &a : g_avisos)
        if (a.compare(0, cod.size() + 1, cod + ":") == 0)
            ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1.0f), "Ficou de fora: %s", a.c_str() + cod.size() + 2);
}

// ---- montar com o jogo aberto: roda o laboratorio.py (PS2_LAB, posto pelo gravar-sessao.bat)
// numa linha separada; no fim o motor rele a pasta de mods e o jogo pega o arquivo novo na
// proxima vez que carregar o personagem (volta para a selecao e escolhe de novo)
std::atomic<int> g_lab{0};  // 0 parado, 1 montando, 2 terminou bem, 3 terminou com erro
std::atomic<bool> g_lab_de_novo{false};
void lab_montar() {
    const char *cmd = std::getenv("PS2_LAB");
    if (!cmd || !*cmd) {
        g_msg = "Para montar com o jogo aberto, abra o jogo pelo gravar-sessao.bat.";
        return;
    }
    int livre = 0;
    if (!g_lab.compare_exchange_strong(livre, 1) && livre == 1) {
        g_lab_de_novo = true;  // ja esta montando: monta de novo quando terminar
        return;
    }
    g_lab = 1;
    const std::string r = arq_receita();
    const std::string log = r.substr(0, r.size() - 15) + "laboratorio.log";
    std::string linha = std::string(cmd) + " > \"" + log + "\" 2>&1";
#ifdef _WIN32
    linha = "\"" + linha + "\"";  // o cmd /c tira as aspas de fora
#endif
    std::thread([linha] {
        int ok;
        do {
            g_lab_de_novo = false;
            ok = std::system(linha.c_str());
        } while (g_lab_de_novo.load());
        g_lab = ok == 0 ? 2 : 3;
    }).detach();
}
// chamado a cada quadro do painel: quando a montagem termina, o motor rele a pasta
void lab_acompanhar() {
    const int e = g_lab.load();
    if (e != 2 && e != 3) return;
    g_lab = 0;
    ps2::mods::recarregar();
    g_avisos_lidos = false;
    g_situacao_lida = false;
    const std::string fim = e == 2 ? "Pronto! Volte para a seleção e escolha o personagem de novo."
                                   : "A montagem deu erro: veja mods\\laboratorio.log.";
    // a mensagem de quem pediu a montagem (troca, Laboratorio, Voltar ao original) continua, com o fim
    const std::size_t montando = g_msg.find(" Montando");
    g_msg = (montando != std::string::npos ? g_msg.substr(0, montando) : g_msg) + (g_msg.empty() ? "" : " ") + fim;
}

void secao_laboratorio(const Personagem &p, const std::vector<Personagem> &lista) {
    if (!ImGui::CollapsingHeader("Laboratório: levar golpes de outros personagens")) return;
    if (arq_receita().empty()) {
        ImGui::TextDisabled("Sem pasta de mods (PS2_MODS).");
        return;
    }
    if (!g_rec_lida) ler_receita();
    mostrar_avisos(p.cod);
    static int origem = 57;
    const Personagem *o = nullptr;
    for (const Personagem &x : lista)
        if (x.id == origem) o = &x;
    char prev[48];
    std::snprintf(prev, sizeof prev, o ? "#%d  %s" : "#%d", origem, o ? o->cod.c_str() : "");
    ImGui::TextUnformatted("De quem:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(200);
    if (ImGui::BeginCombo("##origem", prev)) {
        for (const Personagem &x : lista) {
            char r[48];
            std::snprintf(r, sizeof r, "#%d  %s", x.id, x.cod.c_str());
            if (x.cod != p.cod && ImGui::Selectable(r, x.id == origem)) origem = x.id;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Marque os golpes que o %s leva: monta na hora (volte para a seleção e escolha de novo).", p.cod.c_str());
    if (!o) return;
    std::vector<std::string> &leva = g_receita[p.cod];
    const std::uint32_t f = o->ficha, n = r32(f + 0x28), cmds = r32(f + 0x2C), ng = r32(f + 0x38), golpes = r32(f + 0x3C);
    const std::uint32_t anims = r32(f + 0x48), na = r32(f + 0x44);
    std::uint32_t nomes = 0;
    if (o->id < 94) {
        nomes = r32(kNomes + 4u * o->id);
        if (nomes < 0x8F3D00 || nomes > 0x940000) nomes = 0;
    }
    if (ImGui::BeginTable("lab", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY, ImVec2(0, 260))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Levar", ImGuiTableColumnFlags_WidthFixed, 60);
        ImGui::TableSetupColumn("Golpe");
        ImGui::TableSetupColumn("Botões (no dono)");
        ImGui::TableSetupColumn("Animação");
        ImGui::TableHeadersRow();
        for (std::uint32_t i = 0; i < n && i < 256; ++i) {
            const std::uint32_t c = cmds + 0x54 * i;
            if (!(r32(c + 0x10) & 0x1)) continue;
            const std::uint32_t primeiro = r32(c + 0x50), fim = i + 1 < n ? r32(c + 0x54 + 0x50) : ng;
            std::string anim;
            for (std::uint32_t g = primeiro; g < fim && g < ng && g < primeiro + 16 && anim.empty(); ++g) {
                const std::uint32_t m = golpes + 0x4C * g, pos = r32(m) & 0xFFFF;
                if (r32(m + 0x1C) == 0x12 && r32(m + 0x20) != 0x80018001u && pos < na) anim = texto_em(r32(anims + 4 * pos), 40);
            }
            if (anim.rfind("ANM_p", 0) != 0 || anim.compare(5, 3, o->cod) != 0) continue;  // so animacoes do proprio dono
            const std::string nome = nomes ? texto_em(r32(nomes + 4 * i)) : std::string();
            bool no_ar = false;
            const std::string b = botoes(cmds, n, i, no_ar);
            const auto it = std::find(leva.begin(), leva.end(), anim);
            bool marcado = it != leva.end();
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Checkbox("##levar", &marcado)) {
                if (marcado) leva.push_back(anim);
                else leva.erase(std::find(leva.begin(), leva.end(), anim));
                gravar_receita(p.cod);
                lab_montar();
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(nome.empty() ? "-" : nome.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%s%s", no_ar ? "no ar: " : "", b.c_str());
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", anim.c_str() + 4);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

// ---- a janela
int g_sel = 70;
bool g_so_com_nome = false;
bool g_avancado = false;

void campo_float(const char *rotulo, int id, std::uint32_t a, std::uint32_t copia, float fator, float passo_drag, float max, const char *dica) {
    float v = rf(a) * fator;
    const bool m = mexido(a);
    if (m) ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.55f, 0.35f, 0.05f, 0.9f));
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::DragFloat(rotulo, &v, passo_drag, 0.0f, max, "%.1f")) gravarf(id, a, copia, v / fator);
    if (m) ImGui::PopStyleColor();
    ImGui::SetItemTooltip("%s%s", dica, m ? "\n(mudado)" : "");
}

// ---- trocar a direcao de um golpe (02/12)
// Comandos irmaos = mesmo comando anterior (+0x18 byte baixo), mesmo passo e chao/ar. A direcao
// fica nos bits 0xF600 de +0x1C; nos combos que comecam segurando uma direcao ela tambem fica no
// grupo (+0x14, bits 0x78), que se repete em todos os golpes da sequencia.
constexpr std::uint32_t kBitsDir = 0xF600;
std::uint32_t grupo_da_direcao(std::uint32_t d) {
    return d & 0x200 ? 0x08 : d & 0x400 ? 0x10 : d & 0x1000 ? 0x20 : d & 0x2000 ? 0x40 : 0;
}
void gravar_cmd(int id, std::uint32_t cmds, std::uint32_t vivos, std::uint32_t i, std::uint32_t off, std::uint32_t v) {
    const std::uint32_t a = cmds + 0x54 * i + off;
    gravar32(id, a, na_copia(a, cmds, vivos), v);
}
// comandos da sequencia que comeca em 'raiz' (ela e os que vem depois)
std::vector<std::uint32_t> sequencia(std::uint32_t cmds, std::uint32_t n, std::uint32_t raiz) {
    std::vector<std::uint32_t> v{raiz};
    for (std::size_t k = 0; k < v.size() && v.size() < 32; ++k)
        for (std::uint32_t j = 0; j < n; ++j)
            if ((r32(cmds + 0x54 * j + 0x18) & 0xFF) == v[k] && j != v[k] && (r32(cmds + 0x54 * j + 0x10) & 0x301)) v.push_back(j);
    return v;
}
void por_direcao(int id, std::uint32_t cmds, std::uint32_t vivos, std::uint32_t n, std::uint32_t i, std::uint32_t nova) {
    const std::uint32_t c = cmds + 0x54 * i, ant = r32(c + 0x18) & 0xFF, passo = (r32(c + 0x18) >> 8) & 0xFF, lado = r32(c + 0x14) & 3;
    const std::uint32_t velha = r32(c + 0x1C) & kBitsDir;
    if (velha == nova) return;
    // o irmao que ja usa a direcao nova fica com a velha (nunca dois golpes no mesmo botao)
    for (std::uint32_t j = 0; j < n; ++j) {
        const std::uint32_t o = cmds + 0x54 * j;
        if (j == i || (r32(o + 0x10) & 0x301) != 1 || (r32(o + 0x18) & 0xFF) != ant || ((r32(o + 0x18) >> 8) & 0xFF) != passo ||
            (r32(o + 0x14) & 3) != lado || (r32(o + 0x1C) & kBitsDir) != nova)
            continue;
        gravar_cmd(id, cmds, vivos, j, 0x1C, (r32(o + 0x1C) & ~kBitsDir) | velha);
        if (ant == 0xFF)
            for (std::uint32_t k : sequencia(cmds, n, j))
                gravar_cmd(id, cmds, vivos, k, 0x14, (r32(cmds + 0x54 * k + 0x14) & ~0x78u) | grupo_da_direcao(velha));
    }
    gravar_cmd(id, cmds, vivos, i, 0x1C, (r32(c + 0x1C) & ~kBitsDir) | nova);
    if (ant == 0xFF)
        for (std::uint32_t k : sequencia(cmds, n, i))
            gravar_cmd(id, cmds, vivos, k, 0x14, (r32(cmds + 0x54 * k + 0x14) & ~0x78u) | grupo_da_direcao(nova));
}
// botao de direcao (so combos com direcao, fora agarrao)
void escolha_direcao(int id, std::uint32_t cmds, std::uint32_t vivos, std::uint32_t n, std::uint32_t i) {
    const std::uint32_t c = cmds + 0x54 * i, in = r32(c + 0x10), d = r32(c + 0x1C) & kBitsDir;
    if ((in & 0x301) != 1 || !d) return;
    const bool comeco = (r32(c + 0x18) & 0xFF) == 0xFF, no_ar = (r32(c + 0x14) & 3) == 2;
    // comeco segurando: cima/baixo/frente (tras e o agarrao); finalizacao: as quatro
    std::vector<std::pair<std::uint32_t, const char *>> op;
    op.push_back({0x200, g_simbolos ? "↑" : "cima"});
    op.push_back({0x400, g_simbolos ? "↓" : "baixo"});
    if (comeco) {
        if (!no_ar) op.push_back({0x1000, g_simbolos ? "→" : "frente"});
    } else {
        op.push_back({0x4000, g_simbolos ? "→" : "frente"});
        op.push_back({0x8000, g_simbolos ? "←" : "trás"});
    }
    const char *atual = "?";
    for (auto &[bit, t] : op)
        if (bit == d) atual = t;
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 3.2f);
    if (ImGui::BeginCombo("##dir", atual)) {
        for (auto &[bit, t] : op)
            if (ImGui::Selectable(t, bit == d)) por_direcao(id, cmds, vivos, n, i, bit);
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Direção deste golpe. Se outro golpe irmão já usa a nova, os dois trocam de lugar.");
}

// ---- golpe inteiro: ao pegar a animacao de outro personagem, copia tambem o acerto do golpe dele
int id_do_codigo(const std::string &cod) {
    for (int k = 1; k < 128; ++k) {
        const std::uint32_t f = r32(kFichas + 8u * k + 4u);
        const std::string arq = na_ram(f) ? texto_em(r32(f + 0x08), 24) : std::string();
        if (arq.size() >= 4 && arq.compare(1, 3, cod) == 0) return k;
    }
    return 0;
}
bool copiar_golpe(int id, std::uint32_t golpe, std::uint32_t golpe_vivo, const std::string &anim) {
    const int dono = id_do_codigo(anim.size() > 8 ? anim.substr(5, 3) : "");
    if (!dono || dono == id) return false;
    const std::uint32_t f = r32(kFichas + 8u * dono + 4u), lista = r32(f + 0x3C), n = r32(f + 0x38), nomes = r32(f + 0x48), na = r32(f + 0x44);
    for (std::uint32_t g = 0; g < n && g < 512; ++g) {
        const std::uint32_t m = lista + 0x4C * g, pos = r32(m) & 0xFFFF;
        if (pos >= na || r32(m + 0x1C) != 0x12 || texto_em(r32(nomes + 4 * pos), 40) != anim) continue;
        for (std::uint32_t o = 4; o < 0x4C; o += 4) gravar32(id, golpe + o, golpe_vivo ? golpe_vivo + o : 0, r32(m + o));
        return true;
    }
    return false;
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
        int achadas = 0;
        for (const Animacao &x : lista) {
            if (filtro[0] && x.nome.find(filtro) == std::string::npos) continue;
            ++achadas;
            if (ImGui::Selectable(x.nome.c_str() + 4, x.pronta == atual)) {
                g_prontas.emplace(celula, atual);
                ps2::st32(celula, x.pronta);  // vale na hora
                // e para a proxima luta: a ficha passa a pedir esse nome (texto fixo do executavel)
                if (const std::uint32_t t = texto_fixo(x.nome)) gravar32(id, nomes + 4 * posicao, 0, t);
                else g_msg = "Trocada nesta luta. " + x.nome + " não tem nome fixo no jogo: o Salvar não guarda esta troca.";
                // golpe de outro personagem: vem junto o acerto dele (osso, quadros, alcance, avanco)
                const std::uint32_t lista = r32(f + 0x3C), vivos = r32(f + 0x40);
                if (copiar_golpe(id, golpe, na_copia(golpe, lista, vivos), x.nome)) g_msg = "Golpe inteiro copiado: " + x.nome.substr(4);
            }
        }
        if (achadas == 0)
            ImGui::TextDisabled("Nenhuma animação com \"%s\" neste personagem.\n"
                                "Para golpes de outro personagem use o botão Trocar\n"
                                "(ou marque no Laboratório).", filtro);
        ImGui::EndCombo();
    }
    if (trocada) ImGui::PopStyleColor();
    ImGui::SetItemTooltip("Animação deste golpe. Só aparecem as que estão no arquivo deste personagem\n"
                          "(golpes de outros entram pelo kit-mods\\animacao.py). Posição %u da lista.", posicao);
}

// ---- trocar um golpe inteiro pelo de outro personagem (modo simples)
// catalogo feito pelo laboratorio.py: animacoes que nao chegam inteiras (clone/objeto) ou nao dao (nao)
std::map<std::string, std::map<std::string, std::string>> g_situacao;
void ler_situacao() {
    g_situacao_lida = true;
    const std::string r = arq_receita();
    if (r.size() < 15) return;
    std::FILE *f = std::fopen((r.substr(0, r.size() - 15) + "laboratorio-catalogo.txt").c_str(), "r");
    if (!f) return;
    std::string l;
    for (int c; (c = std::fgetc(f)) != EOF;) {
        if (c != '\n') {
            l += static_cast<char>(c);
            continue;
        }
        if (l.size() > 4 && l[0] != '#' && l[3] == ':') {
            auto &m = g_situacao[l.substr(0, 3)];
            std::size_t i = 4;
            while (i < l.size()) {
                const std::size_t j = std::min(l.find(' ', i), l.size());
                const std::string par = l.substr(i, j - i);
                const std::size_t eq = par.find('=');
                if (eq != std::string::npos) m[par.substr(0, eq)] = par.substr(eq + 1);
                i = j + 1;
            }
        }
        l.clear();
    }
    std::fclose(f);
}
// 0 = so o corpo, 1 = clone ou objeto nao aparecem, 2 = nao da para levar
int nivel(const std::string &cod, const std::string &anim, std::string *motivo = nullptr) {
    if (!g_situacao_lida) ler_situacao();
    const auto c = g_situacao.find(cod);
    if (c == g_situacao.end()) return 0;
    const auto a = c->second.find(anim);
    if (a == c->second.end()) return 0;
    if (motivo) *motivo = a->second;
    return a->second == "nao" ? 2 : 1;
}

// golpes do comando i: do primeiro (+0x50) ate o comeco do proximo trecho da lista
std::pair<std::uint32_t, std::uint32_t> faixa(std::uint32_t f, std::uint32_t i) {
    const std::uint32_t n = r32(f + 0x28), cmds = r32(f + 0x2C), ng = r32(f + 0x38);
    const std::uint32_t ini = r32(cmds + 0x54 * i + 0x50);
    std::uint32_t fim = ng;
    for (std::uint32_t k = 0; k < n && k < 256; ++k) {
        const std::uint32_t g = r32(cmds + 0x54 * k + 0x50);
        if (g > ini && g < fim) fim = g;
    }
    return {ini, std::min(fim, ini + 16)};
}

// a pior situacao entre as animacoes do proprio dono usadas pelo comando
int nivel_do_comando(const Personagem &o, std::uint32_t i, std::string &motivo) {
    const std::uint32_t f = o.ficha, golpes = r32(f + 0x3C), nomes = r32(f + 0x48), na = r32(f + 0x44);
    const auto [ini, fim] = faixa(f, i);
    int pior = 0;
    for (std::uint32_t g = ini; g < fim; ++g) {
        const std::uint32_t pos = r32(golpes + 0x4C * g) & 0xFFFF;
        if (pos >= na) continue;
        const std::string a = texto_em(r32(nomes + 4 * pos), 40);
        std::string m;
        const int v = nivel(o.cod, a, &m);
        if (v > pior) {
            pior = v;
            motivo = m;
        }
    }
    return pior;
}

// trocas feitas nesta sessao: (personagem, comando) -> o que entrou
std::map<std::pair<int, std::uint32_t>, std::string> g_trocas;

void trocar_comando(const Personagem &p, std::uint32_t it, const Personagem &o, std::uint32_t is, const std::string &rotulo) {
    const std::uint32_t f = p.ficha, cmds = r32(f + 0x2C), cvivos = r32(f + 0x30);
    const std::uint32_t golpes = r32(f + 0x3C), gvivos = r32(f + 0x40), ng = r32(f + 0x38);
    const std::uint32_t nomes = r32(f + 0x48), na = r32(f + 0x44), viva = r32(f + 0x4C);
    const std::uint32_t fo = o.ficha, ocmds = r32(fo + 0x2C), ogolpes = r32(fo + 0x3C);
    const std::uint32_t onomes = r32(fo + 0x48), ona = r32(fo + 0x44);
    const auto [pt, ft] = faixa(f, it);
    const auto [ps, fs] = faixa(fo, is);
    const std::uint32_t partes = std::min(ft - pt, fs - ps);
    bool reabrir = false;
    int compartilhadas = 0;
    std::vector<std::string> &leva = g_receita[p.cod];
    if (!g_rec_lida) ler_receita();
    for (std::uint32_t k = 0; k < partes; ++k) {
        const std::uint32_t gt = golpes + 0x4C * (pt + k), gs = ogolpes + 0x4C * (ps + k);
        for (std::uint32_t off = 4; off < 0x4C; off += 4) gravar32(p.id, gt + off, na_copia(gt + off, golpes, gvivos), r32(gs + off));
        const std::uint32_t st = r32(gt) & 0xFFFF, ss = r32(gs) & 0xFFFF;
        if (st >= na || ss >= ona) continue;
        const std::uint32_t texto = r32(onomes + 4 * ss);
        const std::string anim = texto_em(texto, 40);
        // so as animacoes do proprio dono; as genericas do jogo ficam como estao
        if (anim.size() < 9 || anim.compare(0, 5, "ANM_p") != 0 || anim.compare(5, 3, o.cod) != 0) continue;
        if (texto_em(r32(nomes + 4 * st), 40).compare(0, 5, "ANM_p") != 0) continue;
        // a posicao da animacao e usada por golpe de outro comando: trocar mexeria nele tambem
        bool fora = false;
        for (std::uint32_t g = 0; g < ng && g < 512 && !fora; ++g)
            fora = (g < pt || g >= ft) && (r32(golpes + 0x4C * g) & 0xFFFF) == st;
        if (fora) {
            ++compartilhadas;
            continue;
        }
        gravar32(p.id, nomes + 4 * st, 0, texto);  // proxima luta: a ficha pede a animacao nova
        bool ja = false;
        if (na_ram(viva)) {  // nesta luta: se o arquivo ja tem a animacao, vale na hora
            const std::uint32_t celula = viva + 4 * st;
            const auto orig = g_prontas.find(celula);
            const std::uint32_t marca = r32((orig != g_prontas.end() ? orig->second : r32(celula)) + 8);
            for (const Animacao &x : catalogo(viva, marca))
                if (x.nome == anim) {
                    g_prontas.emplace(celula, r32(celula));
                    ps2::st32(celula, x.pronta);
                    ja = true;
                }
        }
        if (!ja) {
            reabrir = true;
            if (std::find(leva.begin(), leva.end(), anim) == leva.end()) leva.push_back(anim);
        }
    }
    // do comando: dano (+0x24), multiplicador (+0x28) e o tipo da acao com o alcance (+0x2C..+0x3C):
    // e ali que o golpe diz que lanca um objeto (o tras + bolinha do Shikamaru: tipo 5, alcance 10000)
    for (std::uint32_t off = 0x24; off <= 0x3C; off += 4) gravar_cmd(p.id, cmds, cvivos, it, off, r32(ocmds + 0x54 * is + off));
    g_trocas[{p.id, it}] = rotulo;
    std::string m = "Trocado por " + rotulo + ".";
    if (fs - ps > partes) m += " O golpe de lá tem " + std::to_string(fs - ps) + " partes e este " + std::to_string(ft - pt) + ": as últimas ficaram de fora.";
    if (compartilhadas) m += " " + std::to_string(compartilhadas) + " animação(ões) usada(s) por outro golpe ficaram como estavam.";
    if (reabrir) {
        gravar_receita(p.cod);
        salvar(p);
        lab_montar();
        m += " Montando o arquivo do " + p.cod + " (alguns segundos)...";
    } else {
        m += " Já vale nesta luta (Salvar para manter).";
    }
    g_msg = m;
}

// ---- voltar um personagem ao original
std::string pasta_mods() {
    const std::string r = arq_receita();
    return r.size() > 15 ? r.substr(0, r.size() - 15) : std::string();  // termina em '/'
}
std::uint32_t u32_em(const std::vector<std::uint8_t> &d, std::size_t o) {
    std::uint32_t v = 0;
    if (o + 4 <= d.size()) std::memcpy(&v, d.data() + o, 4);
    return v;
}
// o valor que o endereco tem ao abrir o jogo: o de outro .patch dos mods (que nao seja golpes-*),
// senao o do executavel (dados-locais\SLES_556.05), senao o do .lutador do personagem portado
bool valor_original(std::uint32_t a, std::uint32_t &v) {
    static bool lido = false;
    static std::vector<std::uint8_t> elf;
    static std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>> lutadores;
    static std::map<std::uint32_t, std::uint32_t> patches;
    const std::string dir = pasta_mods();
    if (dir.empty()) return false;
    if (!lido) {
        lido = true;
        std::ifstream f(dir + "../dados-locais/SLES_556.05", std::ios::binary);
        elf.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        std::error_code ec;
        for (const auto &it : std::filesystem::directory_iterator(dir, ec)) {
            const std::string nome = it.path().filename().string();
            const std::string ext = it.path().extension().string();
            if (ext == ".lutador") {
                std::ifstream l(it.path(), std::ios::binary);
                std::vector<std::uint8_t> d((std::istreambuf_iterator<char>(l)), std::istreambuf_iterator<char>());
                if (d.size() > 28 && std::memcmp(d.data(), "LUTA", 4) == 0)
                    lutadores.emplace_back(u32_em(d, 8), std::vector<std::uint8_t>(d.begin() + 28, d.end()));
            } else if (ext == ".patch" && nome.rfind("golpes-", 0) != 0 && nome.rfind("especial-", 0) != 0) {
                std::ifstream l(it.path());
                for (std::string linha; std::getline(l, linha);) {
                    unsigned lugar = 0, end = 0, bytes = 0;
                    unsigned long long val = 0;
                    if (!linha.empty() && linha[0] != '#' && std::sscanf(linha.c_str(), "%u %x %u %llx", &lugar, &end, &bytes, &val) == 4 &&
                        lugar == 0 && bytes == 4)
                        patches[end] = static_cast<std::uint32_t>(val);
                }
            }
        }
    }
    if (const auto it = patches.find(a); it != patches.end()) {
        v = it->second;
        return true;
    }
    if (elf.size() > 0x34 && std::memcmp(elf.data(), "\x7f" "ELF", 4) == 0) {
        const std::uint32_t phoff = u32_em(elf, 0x1C);
        const std::uint32_t phent = u32_em(elf, 0x28) >> 16, phnum = u32_em(elf, 0x2C) & 0xFFFF;
        for (std::uint32_t i = 0; i < phnum && i < 32; ++i) {
            const std::size_t ph = phoff + static_cast<std::size_t>(i) * phent;
            const std::uint32_t tipo = u32_em(elf, ph), off = u32_em(elf, ph + 4), va = u32_em(elf, ph + 8), tam = u32_em(elf, ph + 16);
            if (tipo == 1 && a >= va && a + 4 <= va + tam && off + (a - va) + 4 <= elf.size()) {
                v = u32_em(elf, off + (a - va));
                return true;
            }
        }
    }
    for (const auto &[carga, corpo] : lutadores)
        if (a >= carga && a + 4 <= carga + corpo.size()) {
            v = u32_em(corpo, a - carga);
            return true;
        }
    return false;
}

void voltar_ao_original(const Personagem &p) {
    desfazer(p.id);  // o que mudou nesta sessao (vale tambem na luta)
    const std::string dir = pasta_mods();
    const std::string arq = dir + "golpes-" + p.cod + ".patch";
    int voltaram = 0, sem = 0;
    if (std::FILE *f = std::fopen(arq.c_str(), "r")) {  // o que foi salvo em sessoes anteriores
        char buf[256];
        while (std::fgets(buf, sizeof buf, f)) {
            unsigned lugar = 0, end = 0, bytes = 0;
            unsigned long long val = 0;
            if (buf[0] == '#' || std::sscanf(buf, "%u %x %u %llx", &lugar, &end, &bytes, &val) != 4 || lugar != 0 || bytes != 4) continue;
            std::uint32_t v = 0;
            if (na_ram(end) && valor_original(end, v)) {
                ps2::st32(end, v);
                ++voltaram;
            } else {
                ++sem;
            }
        }
        std::fclose(f);
        std::error_code ec;
        std::filesystem::rename(arq, arq + ".off", ec);
    }
    if (!g_rec_lida) ler_receita();
    if (!g_receita[p.cod].empty()) {
        g_receita[p.cod].clear();
        gravar_receita(p.cod);
        lab_montar();  // o arquivo de animacoes dele volta ao original
    }
    for (auto it = g_trocas.begin(); it != g_trocas.end();) it = it->first.first == p.id ? g_trocas.erase(it) : std::next(it);
    g_msg = "O " + p.cod + " voltou ao original" + (sem ? " (" + std::to_string(sem) + " valor(es) só voltam ao abrir o jogo de novo)" : "") +
            ". Volte para a seleção e escolha ele de novo.";
    (void)voltaram;
}

// ---- habilidades: jutsus (cima/baixo + bolinha), especial (triangulo + bolinha) e item (L2)
// as mesmas listas e arquivos da janela antiga (habilidades.ps1): mods\lista-*.txt, jutsus.txt,
// itens.txt e especial-<cod>.patch; o motor rele tudo na hora (volta para a selecao e escolhe de novo)
struct Opcao {
    int valor;
    std::string texto;
};
std::vector<std::string> linhas_de(const std::string &arq) {
    std::vector<std::string> v;
    std::ifstream f(pasta_mods() + arq);
    for (std::string l; std::getline(f, l);) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        v.push_back(l);
    }
    return v;
}
std::vector<std::string> partes(const std::string &l, char sep) {
    std::vector<std::string> v;
    std::size_t i = 0;
    while (true) {
        const std::size_t j = l.find(sep, i);
        v.push_back(l.substr(i, j == std::string::npos ? std::string::npos : j - i));
        if (j == std::string::npos) break;
        i = j + 1;
    }
    return v;
}
bool g_hab_lidas = false;
std::vector<Opcao> g_jutsus, g_buffs, g_itens;
void ler_listas() {
    g_hab_lidas = true;
    g_jutsus.clear();
    g_buffs = {{-1, "Original do personagem"}};
    g_itens = {{0, "Original (o do personagem ou do modelo)"}};
    for (const std::string &l : linhas_de("lista-jutsus.txt")) {
        if (l.empty() || l[0] == '#') continue;
        const auto c = partes(l, '|');
        if (c.size() < 3) continue;
        const int n = std::atoi(c[0].c_str());
        g_jutsus.push_back({n, std::to_string(n) + "  " + c[2] + "  (" + c[1] + ", " + (n % 2 ? "cha1" : "cha0") + ")" + (c.size() > 3 && c[3] == "1" ? "  *" : "")});
    }
    for (const std::string &l : linhas_de("lista-buffs.txt")) {
        if (l.empty() || l[0] == '#') continue;
        const auto c = partes(l, '|');
        if (c.size() < 4) continue;
        const bool drena = c.size() > 4 && c[4].find('-') != std::string::npos;
        g_buffs.push_back({std::atoi(c[0].c_str()), c[0] + "  buff do " + c[1] + "   " + c[2] + "   " + c[3] + " quadros" + (drena ? "  [drena chakra]" : "")});
    }
    for (const std::string &l : linhas_de("lista-itens.txt")) {
        if (l.empty() || l[0] == '#') continue;
        const auto c = partes(l, '|');
        if (c.size() < 2) continue;
        std::string quem = c.size() > 2 ? c[2] : "";
        if (quem.size() > 60) quem = quem.substr(0, 60) + "...";
        g_itens.push_back({std::atoi(c[0].c_str()), c[0] + "  " + c[1] + "   (" + quem + ")"});
    }
}
// valor de uma linha "cod a b" de jutsus.txt / itens.txt
std::vector<int> valores_de(const std::string &arq, const std::string &cod) {
    for (const std::string &l : linhas_de(arq)) {
        if (l.empty() || l[0] == '#') continue;
        std::istringstream w(l);
        std::string c;
        std::vector<int> v;
        if (!(w >> c) || c != cod) continue;
        for (int x; w >> x;) v.push_back(x);
        return v;
    }
    return {};
}
// troca (ou tira, se 'nova' vazia) a linha do personagem num arquivo de texto dos mods
void trocar_linha(const std::string &arq, const std::string &cod, const std::string &nova, const char *cabecalho) {
    std::vector<std::string> saida;
    bool achou = false;
    std::vector<std::string> todas = linhas_de(arq);
    if (todas.empty()) todas.push_back(cabecalho);
    for (const std::string &l : todas) {
        std::istringstream w(l);
        std::string c;
        if (!l.empty() && l[0] != '#' && (w >> c) && c == cod) {
            if (!achou && !nova.empty()) saida.push_back(nova);
            achou = true;
        } else {
            saida.push_back(l);
        }
    }
    if (!achou && !nova.empty()) saida.push_back(nova);
    std::ofstream f(pasta_mods() + arq, std::ios::binary);
    for (const std::string &l : saida) f << l << "\r\n";
}
int especial_atual(const std::string &cod) {
    for (const std::string &l : linhas_de("especial-" + cod + ".patch"))
        if (l.rfind("# estado:", 0) == 0) return std::atoi(l.c_str() + 9);
    return -1;
}
std::uint32_t bytes_originais(std::uint32_t a, int n) {
    std::uint32_t w = 0;
    if (!valor_original(a & ~3u, w)) w = r32(a & ~3u);
    w >>= 8 * (a & 3u);
    return n == 4 ? w : w & ((1u << (8 * n)) - 1);
}
void gravar_especial(const Personagem &p, int est) {
    const std::uint32_t id = static_cast<std::uint32_t>(p.id);
    std::vector<std::string> l = {"# Especial (triangulo + bolinha) do " + p.cod + ", gravado pelo painel F1.", "# estado: " + std::to_string(est)};
    const struct { std::uint32_t a; int n; std::uint32_t v; const char *nota; } campos[] = {
        {0x5B7460 + 4 * id, 4, 0x006118E8, "# lista de ultimates (0x5B7460): a do personagem 88, tres \"Chakra Release\" sem cena"},
        {0x5B75E0 + 2 * id, 2, 0x00CB, "# ultimate padrao (0x5B75E0, 2 bytes): o registro 203"},
        {0x5C8FD2 + 4 * id, 1, 0x40, "# o bit 0x40 que liga o Chakra Release (0x5C8FD0, terceiro byte)"},
        {0x5C91B0 + 8 * id, 4, static_cast<std::uint32_t>(est), "# estado aceito para soltar o chakra (0x5C91B0: valor e quantidade 1)"},
        {0x5C91B4 + 8 * id, 4, 1, nullptr},
    };
    char b[64];
    for (const auto &c : campos) {
        if (est >= 0) {
            if (c.nota) l.push_back(c.nota);
            for (int lugar : {0, 1}) {
                std::snprintf(b, sizeof b, "%d %08x %d %0*x", lugar, c.a, c.n, 2 * c.n, c.v);
                l.push_back(b);
            }
        } else {  // original: os valores do jogo, uma vez (tiram o que um especial anterior deixou)
            std::snprintf(b, sizeof b, "0 %08x %d %0*x", c.a, c.n, 2 * c.n, bytes_originais(c.a, c.n));
            l.push_back(b);
        }
    }
    std::ofstream f(pasta_mods() + "especial-" + p.cod + ".patch", std::ios::binary);
    for (const std::string &x : l) f << x << "\r\n";
    if (est >= 0) {  // os 3 registros de ultimate do 88, que os personagens com buff usam
        std::ofstream r(pasta_mods() + "especial-registros.patch", std::ios::binary);
        r << "# Os 3 registros de ultimate do personagem 88 (203, 204, 205; tabela carregada do disco em 0x920610,\r\n"
          << "# so a cada quadro): o buff que eles dao. Gravado pelo painel F1.\r\n# estado: " << est << "\r\n";
        for (std::uint32_t a : {0x9215FAu, 0x92160Eu, 0x921622u}) {
            std::snprintf(b, sizeof b, "1 %08x 2 %04x", a, static_cast<unsigned>(est));
            r << b << "\r\n";
        }
    }
}
// caixa com busca: escolhe um valor de uma lista
char g_hab_busca[40] = "";  // busca de cima: filtra as quatro listas de uma vez
bool escolher(const char *id, const std::vector<Opcao> &lista, int &valor) {
    const Opcao *atual = nullptr;
    for (const Opcao &o : lista)
        if (o.valor == valor) atual = &o;
    const std::string mostra = atual ? atual->texto : std::to_string(valor);
    bool mudou = false;
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::SetNextWindowSizeConstraints(ImVec2(400, 0), ImVec2(900, 500));
    if (ImGui::BeginCombo(id, mostra.c_str(), ImGuiComboFlags_HeightLarge)) {
        static char filtro[40] = "";
        if (ImGui::IsWindowAppearing()) {
            filtro[0] = 0;
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##busca", "buscar (nome ou código: rasengan, kkw...)", filtro, sizeof filtro);
        std::string f = filtro, g = g_hab_busca;
        for (char &c : f) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (char &c : g) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        int mostrados = 0;
        for (const Opcao &o : lista) {
            std::string t = o.texto;
            for (char &c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            // a escolhida aparece sempre; o resto passa pelas duas buscas
            if (o.valor != valor && ((!f.empty() && t.find(f) == std::string::npos) || (!g.empty() && t.find(g) == std::string::npos))) continue;
            ++mostrados;
            if (ImGui::Selectable(o.texto.c_str(), o.valor == valor)) {
                valor = o.valor;
                mudou = true;
            }
        }
        if (mostrados <= 1 && (filtro[0] || g_hab_busca[0])) ImGui::TextDisabled("Nada com esse texto.");
        ImGui::EndCombo();
    }
    return mudou;
}
void secao_habilidades(const Personagem &p) {
    if (!ImGui::CollapsingHeader("Habilidades: jutsus, especial e item")) return;
    if (pasta_mods().empty()) {
        ImGui::TextDisabled("Sem pasta de mods (PS2_MODS).");
        return;
    }
    if (!g_hab_lidas) ler_listas();
    static int de = -1, cima = 0, baixo = 0, esp = -1, item = 0;
    if (de != p.id) {  // valores atuais do personagem escolhido
        de = p.id;
        const auto j = valores_de("jutsus.txt", p.cod);
        cima = j.size() >= 2 ? j[0] : 2 * p.id;
        baixo = j.size() >= 2 ? j[1] : 2 * p.id + 1;
        esp = especial_atual(p.cod);
        const auto it = valores_de("itens.txt", p.cod);
        item = it.empty() ? 0 : it[0];
    }
    ImGui::SetNextItemWidth(360);
    ImGui::InputTextWithHint("##habbusca", "Buscar nas listas abaixo (rasengan, chidori, kkw, kunai...)", g_hab_busca, sizeof g_hab_busca);
    if (g_hab_busca[0]) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Limpar")) g_hab_busca[0] = 0;
    }
    if (ImGui::BeginTable("hab", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("o", ImGuiTableColumnFlags_WidthFixed, 190);
        ImGui::TableSetupColumn("v");
        const auto linha = [](const char *rot) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(rot);
            ImGui::TableNextColumn();
        };
        linha(g_simbolos ? "Cima + ○ (jutsu 1)" : "Cima + O (jutsu 1)");
        escolher("##cima", g_jutsus, cima);
        linha(g_simbolos ? "Baixo + ○ (jutsu 2)" : "Baixo + O (jutsu 2)");
        escolher("##baixo", g_jutsus, baixo);
        linha(g_simbolos ? "Especial (△ + ○)" : "Especial (Tri + O)");
        escolher("##esp", g_buffs, esp);
        linha("Item (L2)");
        escolher("##item", g_itens, item);
        ImGui::EndTable();
    }
    if (cima % 2) ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1.0f), "O jutsu 1 é cha1 (número ímpar): o especial fica sem animação e o personagem trava parado.");
    ImGui::TextDisabled("* = o jogo deixa trocar no Customize Jutsu. Uma escolha feita na tela Customize Jutsu do jogo vale mais que esta.\n"
                        "Especial: todos os personagens com buff usam os mesmos 3 registros (os do 88), então vale o último buff escolhido.");
    if (ImGui::Button("Aplicar habilidades")) {
        const bool padrao = cima == 2 * p.id && baixo == 2 * p.id + 1;  // os dele: sem linha
        trocar_linha("jutsus.txt", p.cod, padrao ? std::string() : p.cod + " " + std::to_string(cima) + " " + std::to_string(baixo),
                     "# Jutsus: codigo, jutsu 1 (cima + bolinha), jutsu 2 (baixo + bolinha). Gravado tambem pelo painel F1.");
        trocar_linha("itens.txt", p.cod, item ? p.cod + " " + std::to_string(item) : std::string(),
                     "# Item proprio de arremesso (L2 na luta, infinito): codigo e item (mods\\lista-itens.txt).");
        if (esp >= 0 || especial_atual(p.cod) >= 0) gravar_especial(p, esp);
        ps2::mods::recarregar();
        ps2::reload_patches_later();
        g_msg = "Habilidades do " + p.cod + " gravadas. Volte para a seleção e escolha ele de novo.";
    }
}

int g_origem_troca = 57;
void botao_trocar(const Personagem &p, std::uint32_t it, const std::vector<Personagem> &lista) {
    if (ImGui::SmallButton("Trocar")) ImGui::OpenPopup("trocar");
    ImGui::SetItemTooltip("Troca este golpe inteiro (animações, avanço, alcance, acerto e dano)\npelo golpe de outro personagem.");
    ImGui::SetNextWindowSizeConstraints(ImVec2(640, 0), ImVec2(900, 560));
    if (!ImGui::BeginPopup("trocar")) return;
    const Personagem *o = nullptr;
    for (const Personagem &x : lista)
        if (x.id == g_origem_troca) o = &x;
    char prev[48];
    std::snprintf(prev, sizeof prev, o ? "#%d  %s" : "#%d", g_origem_troca, o ? o->cod.c_str() : "");
    ImGui::TextUnformatted("Pegar o golpe de:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(200);
    if (ImGui::BeginCombo("##de", prev)) {
        for (const Personagem &x : lista) {
            char r[48];
            std::snprintf(r, sizeof r, "#%d  %s", x.id, x.cod.c_str());
            if (x.id != p.id && ImGui::Selectable(r, x.id == g_origem_troca)) g_origem_troca = x.id;
        }
        ImGui::EndCombo();
    }
    if (o && o->id != p.id) {
        const std::uint32_t f = o->ficha, n = r32(f + 0x28), cmds = r32(f + 0x2C), golpes = r32(f + 0x3C);
        std::uint32_t nomes = 0;
        if (o->id < 94) {
            nomes = r32(kNomes + 4u * o->id);
            if (nomes < 0x8F3D00 || nomes > 0x940000) nomes = 0;
        }
        if (ImGui::BeginTable("origem", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY, ImVec2(0, 420))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Golpe", ImGuiTableColumnFlags_WidthStretch, 2.0f);
            ImGui::TableSetupColumn("Botões (no dono)", ImGuiTableColumnFlags_WidthStretch, 2.0f);
            ImGui::TableSetupColumn("Partes", ImGuiTableColumnFlags_WidthFixed, 50);
            ImGui::TableSetupColumn("Como fica", ImGuiTableColumnFlags_WidthStretch, 2.0f);
            ImGui::TableHeadersRow();
            for (std::uint32_t i = 0; i < n && i < 256; ++i) {
                const std::uint32_t c = cmds + 0x54 * i;
                if (!(r32(c + 0x10) & 0x1)) continue;
                const auto [ini, fim] = faixa(f, i);
                bool ataque = false;
                for (std::uint32_t g = ini; g < fim && !ataque; ++g)
                    ataque = r32(golpes + 0x4C * g + 0x1C) == 0x12 && r32(golpes + 0x4C * g + 0x20) != 0x80018001u;
                if (!ataque) continue;
                std::string nome = nomes ? texto_em(r32(nomes + 4 * i)) : std::string();
                bool no_ar = false;
                const std::string b = botoes(cmds, n, i, no_ar);
                if (nome.empty()) nome = std::string(no_ar ? "no ar: " : "") + b;
                std::string motivo;
                const int v = nivel_do_comando(*o, i, motivo);
                ImGui::PushID(static_cast<int>(i));
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::BeginDisabled(v == 2);
                if (ImGui::Selectable(nome.c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) {
                    trocar_comando(p, it, *o, i, nome + " (" + o->cod + ")");
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndDisabled();
                ImGui::TableNextColumn();
                ImGui::Text("%s%s", no_ar ? "no ar: " : "", b.c_str());
                ImGui::TableNextColumn();
                ImGui::Text("%u", fim - ini);
                ImGui::TableNextColumn();
                if (v == 0) ImGui::TextUnformatted("inteiro");
                else if (v == 2) ImGui::TextDisabled("não dá para levar");
                else ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), motivo == "clone" ? "o clone não aparece" : "a arma/efeito não aparece");
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        if (g_situacao.empty()) ImGui::TextDisabled("(A lista do que dá para levar sai na próxima vez que abrir pelo gravar-sessao.bat.)");
    }
    ImGui::EndPopup();
}

// ---- estudio de golpes, aba Golpe (03/12): a bola de acerto por cima da luta e a faixa de quadros
// Achado nas fotos do teste 5b (03/12, rajada de 10 em 10 quadros, Kakashi socando o Naruto):
//  0x61989C -> camera (0xB3ECA0): +0x40 matriz mundo -> tela (ponto em linha vezes a matriz, divide
//              por w; tela em unidades do GS com centro 2048), +0x200 e +0x210 = cantos da imagem
//              (1792,1824 e 2304,2272: 512 x 448)
//  lutador: +0x30/+0x34/+0x38 posicao (x, profundidade, altura), +0x48 para onde olha (+-pi/2),
//           +0x8C id, +0xC8 lista de golpes da ficha, +0xCC copia viva dos golpes,
//           +0x1C0 quadro atual (short: e por ele que o jogo liga o acerto), +0xB84 animacoes
//           prontas (+0x00 -> nome, +0x0C quantos quadros), +0xB8C animacao atual (posicao),
//           +0xA4C comando atual, +0xA50 -> bloco de acerto do golpe atual (golpe +0x1C; o
//           segundo bloco fica 0x18 depois), +0xE6C modelo: +0x98 lista de ossos (+0x00 matriz no
//           mundo, posicao em +0x30; +0x90 -> nome), +0xC98/+0xCA0 raio e lugar da bola que o jogo
//           calculou (so x e altura; a profundidade fica 0)
//  bloco de acerto: +0x00 tipo (0x12 ataque, 0x28 sem acerto), +0x04 quadros (inicio | fim<<16),
//           +0x08 raio, +0x0C -> nome do osso ("" = corpo), +0x10/+0x14 deslocamento (frente, altura)
// O choque do jogo e no plano x/altura: a bola e um circulo nesse plano, preso ao osso.
constexpr std::uint32_t kCamera = 0x61989C;
std::atomic<bool> g_bolas{false};
bool g_bola_jogo = false;  // desenha tambem a bola que o jogo calculou (conferencia)
bool g_esqueleto = false;  // desenha os ossos (confere se o desenho cai em cima do personagem)

struct Lutador {
    std::uint32_t obj;
    int id;
    std::uint32_t ficha;
};

bool lutador_valido(std::uint32_t obj, Lutador &l) {
    if (!na_ram(obj) || !na_ram(obj + 0xF00)) return false;
    const std::uint32_t id = r32(obj + 0x8C);
    if (id < 1 || id >= 128) return false;
    const std::uint32_t f = r32(kFichas + 8u * id + 4u);
    if (!na_ram(f) || r32(obj + 0xC8) != r32(f + 0x3C)) return false;
    const std::uint32_t m = r32(obj + 0xE6C);
    if (!na_ram(m) || !na_ram(r32(m + 0x98))) return false;
    l = {obj, static_cast<int>(id), f};
    return true;
}

std::vector<Lutador> lutadores_na_luta() {
    std::vector<Lutador> v;
    auto um = [&](std::uint32_t obj) {
        for (const Lutador &x : v)
            if (x.obj == obj) return;
        Lutador l;
        if (v.size() < 4 && lutador_valido(obj, l)) v.push_back(l);
    };
    for (std::uint32_t o : ps2::mods::lutadores()) um(o);
    // sem a sonda: a copia viva dos comandos fica dentro do objeto (+0x1154)
    for (int id = 1; id < 128; ++id) {
        const std::uint32_t f = r32(kFichas + 8u * id + 4u);
        if (!na_ram(f)) continue;
        const std::uint32_t c = r32(f + 0x30);
        if (c >= 0x1154 && na_ram(c)) um(c - 0x1154);
    }
    return v;
}

// tela do jogo: matriz da camera e onde a imagem fica na janela (16:9 ou 4:3, centrada)
struct Tela {
    float m[16];
    float x0 = 1792, y0 = 1824, x1 = 2304, y1 = 2272;
    float ox = 0, oy = 0, w = 0, h = 0;
    bool ok = false;
};

Tela tela_do_jogo(float W, float H) {
    Tela t;
    const std::uint32_t cam = r32(kCamera) & 0x1FFFFFFFu;
    if (!na_ram(cam) || !na_ram(cam + 0x220)) return t;
    for (int i = 0; i < 16; ++i) {
        t.m[i] = rf(cam + 0x40 + 4u * i);
        if (!std::isfinite(t.m[i])) return t;
    }
    const float x0 = rf(cam + 0x200), y0 = rf(cam + 0x204), x1 = rf(cam + 0x210), y1 = rf(cam + 0x214);
    if (x1 - x0 > 64 && x1 - x0 < 2048 && y1 - y0 > 64 && y1 - y0 < 2048) {
        t.x0 = x0;
        t.y0 = y0;
        t.x1 = x1;
        t.y1 = y1;
    }
    const float aspecto = ps2::screen_wide() ? 16.0f / 9.0f : 4.0f / 3.0f;
    t.w = std::min(W, H * aspecto);
    t.h = t.w / aspecto;
    t.ox = (W - t.w) * 0.5f;
    t.oy = (H - t.h) * 0.5f;
    t.ok = true;
    return t;
}

bool projetar(const Tela &t, float x, float y, float z, ImVec2 &p) {
    const float *m = t.m;
    const float X = x * m[0] + y * m[4] + z * m[8] + m[12];
    const float Y = x * m[1] + y * m[5] + z * m[9] + m[13];
    const float W = x * m[3] + y * m[7] + z * m[11] + m[15];
    if (!(W > 1e-3f)) return false;
    p.x = t.ox + (X / W - t.x0) / (t.x1 - t.x0) * t.w;
    p.y = t.oy + (Y / W - t.y0) / (t.y1 - t.y0) * t.h;
    return std::isfinite(p.x) && std::isfinite(p.y) && std::fabs(p.x) < 1e5f && std::fabs(p.y) < 1e5f;
}

// posicao no mundo do osso (nome completo, "OBJ_2cmn00t0 l forearm") no esqueleto do lutador
bool posicao_do_osso(std::uint32_t obj, const std::string &nome, float out[3]) {
    const std::uint32_t m = r32(obj + 0xE6C), lista = r32(m + 0x98);
    if (!na_ram(lista)) return false;
    std::uint32_t n = r32(m + 0x9C) & 0xFFFFu;
    if (n == 0 || n > 128) n = 128;
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::uint32_t no = r32(lista + 4 * i);
        if (!na_ram(no) || !na_ram(no + 0x90)) break;
        if (texto_em(r32(no + 0x90), 48) != nome) continue;
        for (int k = 0; k < 3; ++k) out[k] = rf(no + 0x30 + 4u * k);
        if (out[0] == 0.0f && out[1] == 0.0f && out[2] == 0.0f) return false;
        return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
    }
    return false;
}

// ossos que um golpe pode usar: o nome fica num texto fixo do executavel (vale nas proximas sessoes)
struct Osso {
    const char *nome;  // como no jogo
    const char *pt;    // como aparece no painel
    std::uint32_t texto;
};
const Osso kOssos[] = {
    {"", "corpo (sem osso)", 0x6105C0},
    {"OBJ_2cmn00t0 r hand", "mão direita", 0x4403D0},
    {"OBJ_2cmn00t0 r finger0", "dedos da mão direita", 0x41C380},
    {"OBJ_2cmn00t0 r forearm", "antebraço direito", 0x459360},
    {"OBJ_2cmn00t0 r upperarm", "braço direito", 0x4C26C0},
    {"OBJ_2cmn00t0 r clavicle", "ombro direito", 0x426FC0},
    {"OBJ_2cmn00t0 l hand", "mão esquerda", 0x4690B0},
    {"OBJ_2cmn00t0 l finger0", "dedos da mão esquerda", 0x41C480},
    {"OBJ_2cmn00t0 l forearm", "antebraço esquerdo", 0x41C340},
    {"OBJ_2cmn00t0 l upperarm", "braço esquerdo", 0x464830},
    {"OBJ_2cmn00t0 l clavicle", "ombro esquerdo", 0x41C360},
    {"OBJ_2cmn00t0 r foot", "pé direito", 0x41C4A0},
    {"OBJ_2cmn00t0 r calf", "canela direita", 0x426FE0},
    {"OBJ_2cmn00t0 r thigh", "coxa direita", 0x498860},
    {"OBJ_2cmn00t0 l foot", "pé esquerdo", 0x41C320},
    {"OBJ_2cmn00t0 l calf", "canela esquerda", 0x41C500},
    {"OBJ_2cmn00t0 l thigh", "coxa esquerda", 0x46F6A0},
    {"OBJ_2cmn00t0 head", "cabeça", 0x42B920},
    {"OBJ_2cmn00t0 neck", "pescoço", 0x41B220},
    {"OBJ_2cmn00t0 spine1", "peito", 0x4CB970},
    {"OBJ_2cmn00t0 spine", "barriga", 0x41C3C0},
    {"OBJ_2cmn00t0 pelvis", "quadril", 0x41C3A0},
};

std::string osso_pt(const std::string &nome) {
    for (const Osso &o : kOssos)
        if (nome == o.nome) return o.pt;
    if (nome.empty()) return "corpo (sem osso)";
    const auto p = nome.find(' ');
    return p == std::string::npos ? nome : nome.substr(p + 1);
}

// um bloco de acerto como o jogo usa
struct Acerto {
    std::uint32_t bloco = 0;  // endereco (copia viva)
    int ini = 0, fim = 0;     // quadros (fim < 0: ate o fim da animacao)
    bool todos = false;       // acerta em todos os quadros
    float raio = 0;
    std::string osso;         // nome completo ("" = corpo)
    float frente = 0, alto = 0;
};

bool ler_acerto(std::uint32_t b, Acerto &a) {
    if (!na_ram(b) || !na_ram(b + 0x18)) return false;
    if (r32(b) != 0x12) return false;
    const std::uint32_t q = r32(b + 4);
    a.bloco = b;
    a.todos = q == 0xFFFFFFFFu;
    a.ini = static_cast<int>(q & 0xFFFF);
    a.fim = static_cast<int>(q >> 16);
    if (!a.todos && a.ini >= 0x8000) return false;  // sem acerto (0x8001) ou marca especial
    if (a.fim >= 0x8000) a.fim = -1;
    a.raio = rf(b + 8);
    if (!(a.raio > 0 && a.raio < 5000)) return false;
    a.osso = texto_em(r32(b + 0xC), 48);
    a.frente = rf(b + 0x10);
    a.alto = rf(b + 0x14);
    if (!std::isfinite(a.frente) || std::fabs(a.frente) > 5000) a.frente = 0;
    if (!std::isfinite(a.alto) || std::fabs(a.alto) > 5000) a.alto = 0;
    return true;
}

// o golpe que o lutador esta fazendo agora
struct GolpeAgora {
    std::uint32_t golpe = 0;  // copia viva
    int indice = -1;          // posicao na lista de golpes da ficha
    std::uint32_t comando = 0;
    int quadro = 0, quadros = 0;
    std::string anim;
    Acerto ac[2];
    int n = 0;  // blocos de acerto validos
};

int quadros_da_animacao(std::uint32_t obj, std::string *nome) {
    const std::uint32_t lista = r32(obj + 0xB84);
    const std::uint32_t i = r32(obj + 0xB8C) & 0xFFFF;
    if (!na_ram(lista) || i > 1024) return 0;
    const std::uint32_t a = r32(lista + 4 * i);
    if (!na_ram(a)) return 0;
    if (nome) *nome = texto_em(r32(a), 32);
    const std::uint32_t q = r32(a + 0xC);
    return q > 0 && q < 2000 ? static_cast<int>(q) : 0;
}

bool golpe_agora(const Lutador &l, GolpeAgora &g) {
    const std::uint32_t b = r32(l.obj + 0xA50);
    if (!na_ram(b) || b < 0x1C) return false;
    g.golpe = b - 0x1C;
    if ((r32(g.golpe) & 0xFFFF) == 0xFFFF) return false;  // fim da sequencia: nenhum golpe agora
    const std::uint32_t ng = r32(l.ficha + 0x38);
    for (std::uint32_t base : {r32(l.obj + 0xCC), r32(l.ficha + 0x40)})
        if (na_ram(base) && g.golpe >= base && (g.golpe - base) % 0x4C == 0 && (g.golpe - base) / 0x4C < ng) {
            g.indice = static_cast<int>((g.golpe - base) / 0x4C);
            break;
        }
    g.comando = r32(l.obj + 0xA4C);
    g.quadro = static_cast<std::int16_t>(r32(l.obj + 0x1C0) & 0xFFFF);
    g.quadros = quadros_da_animacao(l.obj, &g.anim);
    g.n = 0;
    for (std::uint32_t off : {0x1Cu, 0x34u}) {
        Acerto a;
        if (ler_acerto(g.golpe + off, a)) g.ac[g.n++] = a;
    }
    return true;
}

bool acerto_ligado(const Acerto &a, int quadro) {
    if (a.todos) return true;
    return quadro >= a.ini && (a.fim < 0 || quadro <= a.fim);
}

// onde fica a bola: no osso (ou no corpo), mais o deslocamento para a frente e para cima
bool centro_da_bola(const Lutador &l, const Acerto &a, float c[3]) {
    if (a.osso.empty() || !posicao_do_osso(l.obj, a.osso, c)) {
        if (!a.osso.empty()) return false;  // osso de outro modelo (invocacao, arma): ainda nao
        for (int k = 0; k < 3; ++k) c[k] = rf(l.obj + 0x30 + 4u * k);
    }
    const float olha = std::sin(rf(l.obj + 0x48));
    c[0] += a.frente * (std::isfinite(olha) ? olha : 1.0f);
    c[2] += a.alto;
    return std::isfinite(c[0]) && std::isfinite(c[2]);
}

// ossos do lutador: um ponto em cada junta e uma linha ate o osso pai (+0x80)
void desenhar_esqueleto(ImDrawList *dl, const Tela &t, std::uint32_t obj) {
    const std::uint32_t m = r32(obj + 0xE6C), lista = r32(m + 0x98);
    if (!na_ram(lista)) return;
    std::uint32_t n = r32(m + 0x9C) & 0xFFFFu;
    if (n == 0 || n > 128) n = 128;
    std::map<std::uint32_t, ImVec2> pos;
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::uint32_t no = r32(lista + 4 * i);
        if (!na_ram(no) || !na_ram(no + 0x90)) break;
        if (texto_em(r32(no + 0x90), 48).empty()) continue;
        const float x = rf(no + 0x30), y = rf(no + 0x34), z = rf(no + 0x38);
        // ossos sem uso (rabo, pano) ficam parados perto da origem, longe do lutador: fora
        if (std::fabs(x - rf(obj + 0x30)) > 400.0f || std::fabs(z - rf(obj + 0x38)) > 500.0f) continue;
        ImVec2 p;
        if (projetar(t, x, y, z, p)) pos[no] = p;
    }
    for (const auto &[no, p] : pos) {
        const auto pai = pos.find(r32(no + 0x80));
        if (pai != pos.end()) dl->AddLine(pai->second, p, IM_COL32(120, 255, 160, 200), 1.5f);
        dl->AddCircleFilled(p, 2.5f, IM_COL32(255, 255, 255, 220));
    }
}

// circulo de raio r no plano x/altura em volta de c, na tela
void desenhar_circulo(ImDrawList *dl, const Tela &t, const float c[3], float r, ImU32 linha, ImU32 cheio, float grossura) {
    constexpr int kPontos = 40;
    ImVec2 pts[kPontos];
    for (int i = 0; i < kPontos; ++i) {
        const float ang = 6.2831853f * static_cast<float>(i) / kPontos;
        if (!projetar(t, c[0] + r * std::cos(ang), c[1], c[2] + r * std::sin(ang), pts[i])) return;
    }
    if (cheio) dl->AddConvexPolyFilled(pts, kPontos, cheio);
    dl->AddPolyline(pts, kPontos, linha, ImDrawFlags_Closed, grossura);
}

// ultimo golpe com acerto visto em cada personagem (para mexer depois que o golpe acaba)
struct Ultimo {
    std::uint32_t obj = 0, golpe = 0;
    int indice = -1;
    std::uint32_t comando = 0;
    int quadros = 0;
    std::string anim;
};
std::map<int, Ultimo> g_ultimo;
std::vector<Lutador> g_na_luta;              // lutadores achados neste quadro (painel ou bolas ligados)
std::atomic<bool> g_escolher_lutador{false};  // F1 acabou de abrir: escolher quem esta lutando

void acompanhar(const std::vector<Lutador> &lut) {
    for (const Lutador &l : lut) {
        GolpeAgora g;
        if (!golpe_agora(l, g) || g.n == 0) continue;
        Ultimo &u = g_ultimo[l.id];
        u.obj = l.obj;
        u.golpe = g.golpe;
        u.indice = g.indice;
        u.comando = g.comando;
        u.quadros = g.quadros;
        u.anim = g.anim;
    }
}

void desenhar_bolas(const std::vector<Lutador> &lut, float W, float H) {
    const Tela t = tela_do_jogo(W, H);
    if (!t.ok) return;
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    float y_texto = t.oy + 8;
    if (ps2::pausado()) {
        const char *aviso = "PAUSADO   F3 continua   F4 anda um quadro";
        dl->AddRectFilled(ImVec2(t.ox + 6, y_texto - 2), ImVec2(t.ox + 14 + ImGui::CalcTextSize(aviso).x, y_texto + ImGui::GetTextLineHeight() + 2),
                          IM_COL32(120, 20, 20, 200), 4.0f);
        dl->AddText(ImVec2(t.ox + 10, y_texto), IM_COL32(255, 255, 255, 255), aviso);
        y_texto += ImGui::GetTextLineHeight() + 6;
    }
    for (const Lutador &l : lut) {
        GolpeAgora g;
        const bool tem = golpe_agora(l, g);
        const std::string arq = texto_em(r32(l.ficha + 0x08), 24);
        const std::string cod = arq.size() >= 4 ? arq.substr(1, 3) : std::string("?");
        char linha[200];
        if (tem && g.n) {
            const Acerto &a = g.ac[0];
            char faixa[40];
            if (a.todos) std::snprintf(faixa, sizeof faixa, "todos");
            else if (a.fim < 0) std::snprintf(faixa, sizeof faixa, "%d até o fim", a.ini);
            else std::snprintf(faixa, sizeof faixa, "%d a %d", a.ini, a.fim);
            std::snprintf(linha, sizeof linha, "%s  golpe %d  %s  quadro %d de %d  acerto %s", cod.c_str(), g.indice, g.anim.c_str(), g.quadro,
                          g.quadros, faixa);
        } else if (tem) {
            std::snprintf(linha, sizeof linha, "%s  golpe %d  %s  quadro %d de %d  (sem acerto)", cod.c_str(), g.indice, g.anim.c_str(), g.quadro, g.quadros);
        } else {
            std::snprintf(linha, sizeof linha, "%s", cod.c_str());
        }
        dl->AddRectFilled(ImVec2(t.ox + 6, y_texto - 2), ImVec2(t.ox + 14 + ImGui::CalcTextSize(linha).x, y_texto + ImGui::GetTextLineHeight() + 2),
                          IM_COL32(0, 0, 0, 150), 4.0f);
        dl->AddText(ImVec2(t.ox + 10, y_texto), IM_COL32(255, 255, 255, 230), linha);
        y_texto += ImGui::GetTextLineHeight() + 6;
        if (g_esqueleto) desenhar_esqueleto(dl, t, l.obj);
        if (!tem) continue;
        for (int k = 0; k < g.n; ++k) {
            const Acerto &a = g.ac[k];
            float c[3];
            if (!centro_da_bola(l, a, c)) continue;
            const bool ligado = acerto_ligado(a, g.quadro);
            const bool antes = !a.todos && g.quadro < a.ini;
            ImU32 cor, cheio = 0;
            float gr = 2.0f;
            if (ligado) {
                cor = k ? IM_COL32(255, 150, 40, 255) : IM_COL32(255, 60, 60, 255);
                cheio = k ? IM_COL32(255, 150, 40, 80) : IM_COL32(255, 40, 40, 90);
                gr = 3.0f;
            } else if (antes) {
                cor = IM_COL32(255, 230, 80, 200);
            } else {
                cor = IM_COL32(170, 170, 170, 120);
            }
            desenhar_circulo(dl, t, c, a.raio, cor, cheio, gr);
            ImVec2 p;
            if (projetar(t, c[0], c[1], c[2], p)) dl->AddCircleFilled(p, 3.0f, cor);
        }
        // a bola que o jogo calculou neste quadro (so x e altura)
        if (g_bola_jogo && g.n && acerto_ligado(g.ac[0], g.quadro)) {
            const float r = rf(l.obj + 0xC98);
            const float c[3] = {rf(l.obj + 0xCA0), 0.0f, rf(l.obj + 0xCA8)};
            if (r > 0 && r < 5000) desenhar_circulo(dl, t, c, r, IM_COL32(80, 220, 255, 230), 0, 1.5f);
        }
    }
}

// ---- secao do painel: o golpe ao vivo (faixa de quadros, quadros do acerto, raio e osso)
const Ultimo *ultimo_de(int id) {
    const auto it = g_ultimo.find(id);
    return it == g_ultimo.end() ? nullptr : &it->second;
}

void escolha_osso(int id, std::uint32_t campo, std::uint32_t copia) {
    const std::string agora = texto_em(r32(copia ? copia : campo), 48);
    ImGui::SetNextItemWidth(260);
    if (ImGui::BeginCombo("Osso", osso_pt(agora).c_str())) {
        for (const Osso &o : kOssos) {
            if (texto_em(o.texto, 48) != o.nome) continue;  // executavel diferente: nao oferece
            if (ImGui::Selectable(o.pt, agora == o.nome)) gravar32(id, campo, copia, o.texto);
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Parte do corpo onde fica a bola de acerto.\n(%s)", agora.empty() ? "corpo" : agora.c_str());
}

// faixa de quadros: arraste para marcar os quadros do acerto
void faixa_de_quadros(int id, std::uint32_t campo, std::uint32_t copia, int quadros, int quadro_agora) {
    const std::uint32_t q = r32(copia ? copia : campo);
    int ini = static_cast<int>(q & 0xFFFF), fim = static_cast<int>(q >> 16);
    const bool todos = q == 0xFFFFFFFFu;
    if (fim >= 0x8000) fim = quadros - 1;
    const int n = std::clamp(quadros > 0 ? quadros : std::max(fim + 4, 12), 1, 300);
    const float largura = ImGui::GetContentRegionAvail().x;
    const float cel = std::clamp(largura / static_cast<float>(n), 6.0f, 28.0f), alto = 30.0f;
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("faixa", ImVec2(cel * n, alto + ImGui::GetTextLineHeight()));
    ImDrawList *dl = ImGui::GetWindowDrawList();
    static int ancora = -1;
    const int sob = std::clamp(static_cast<int>((ImGui::GetIO().MousePos.x - p0.x) / cel), 0, n - 1);
    if (ImGui::IsItemActivated()) ancora = sob;
    if (ImGui::IsItemActive() && ancora >= 0) {
        ini = std::min(ancora, sob);
        fim = std::max(ancora, sob);
        const std::uint32_t novo = static_cast<std::uint32_t>(ini) | (static_cast<std::uint32_t>(fim) << 16);
        if (novo != q) gravar32(id, campo, copia, novo);
    }
    if (ImGui::IsItemDeactivated()) ancora = -1;
    for (int i = 0; i < n; ++i) {
        const ImVec2 a(p0.x + cel * i, p0.y), b(p0.x + cel * (i + 1) - 1, p0.y + alto);
        const bool dentro = todos || (i >= ini && i <= fim && ini < 0x8000);
        dl->AddRectFilled(a, b, dentro ? IM_COL32(220, 50, 50, 230) : IM_COL32(60, 60, 70, 230), 2.0f);
        if (i == quadro_agora) dl->AddRect(a, b, IM_COL32(255, 255, 255, 255), 2.0f, 0, 2.5f);
        if (i % 5 == 0) {
            char t[8];
            std::snprintf(t, sizeof t, "%d", i);
            dl->AddText(ImVec2(a.x, b.y + 1), IM_COL32(200, 200, 200, 255), t);
        }
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Quadro %d. Arraste na faixa para marcar os quadros em que o golpe acerta.\nVermelho = acerta; contorno branco = quadro de agora.", sob);
}

void secao_golpe_ao_vivo(const Personagem &p) {
    if (!ImGui::CollapsingHeader("Golpe ao vivo (bola de acerto e quadros)")) return;
    ImGui::TextWrapped("Como usar: faça um golpe na luta. Ele aparece aqui embaixo. A faixa mostra os quadros da animação, do começo "
                       "ao fim; os quadrados vermelhos são os quadros em que o golpe machuca. Arraste com o mouse em cima da faixa "
                       "para escolher esses quadros e faça o golpe de novo para ver.");
    ImGui::TextWrapped("Na luta (F2): bola amarela = o golpe ainda vai machucar; vermelha = está machucando agora (quem encostar "
                       "nela leva o golpe); cinza = já passou. Raio = tamanho da bola. Osso = parte do corpo que leva a bola.");
    bool b = g_bolas.load();
    if (ImGui::Checkbox("Mostrar a bola de acerto na luta (F2)", &b)) g_bolas = b;
    ImGui::SetItemTooltip("Desenha a bola de acerto por cima da luta, também com o painel fechado.\n"
                          "Amarela = ainda vai acertar; vermelha = acertando agora; cinza = já passou.");
    ImGui::SameLine();
    if (ImGui::Button(ps2::pausado() ? "Continuar (F3)" : "Pausar (F3)")) ps2::pausar(!ps2::pausado());
    ImGui::SetItemTooltip("Congela a luta para olhar o golpe com calma. O painel e a bola continuam funcionando.");
    ImGui::SameLine();
    ImGui::BeginDisabled(!ps2::pausado());
    if (ImGui::Button("Andar 1 quadro (F4)")) ps2::avancar_quadro();
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Com a luta pausada, anda um quadro do jogo por vez. F4 segurado anda sem parar, devagar.");
    if (g_avancado) {
        ImGui::SameLine();
        ImGui::Checkbox("Conferir com a do jogo", &g_bola_jogo);
        ImGui::SetItemTooltip("Desenha também, em azul, a bola que o próprio jogo calculou no quadro do acerto.");
        ImGui::SameLine();
        ImGui::Checkbox("Esqueleto", &g_esqueleto);
        ImGui::SetItemTooltip("Desenha os ossos dos lutadores (pontos e linhas): serve para conferir se o desenho cai em cima do personagem.");
    }
    const Ultimo *u = ultimo_de(p.id);
    Lutador l;
    if (!u || !lutador_valido(u->obj, l) || l.id != p.id) {
        ImGui::TextDisabled("Entre numa luta (modo treino) com o %s e faça um golpe: ele aparece aqui.", p.cod.c_str());
        return;
    }
    const std::uint32_t golpes = r32(p.ficha + 0x3C), ng = r32(p.ficha + 0x38);
    if (u->indice < 0 || static_cast<std::uint32_t>(u->indice) >= ng || !na_ram(golpes)) {
        ImGui::TextDisabled("Não achei este golpe na lista do personagem.");
        return;
    }
    const std::uint32_t fixo = golpes + 0x4C * static_cast<std::uint32_t>(u->indice);
    const std::uint32_t vivo = u->golpe != fixo ? u->golpe : 0;
    // o comando: nome e posicao
    const std::uint32_t cmds = r32(p.ficha + 0x30), n = r32(p.ficha + 0x28);
    int ci = -1;
    if (na_ram(cmds) && u->comando >= cmds && (u->comando - cmds) % 0x54 == 0 && (u->comando - cmds) / 0x54 < n) ci = static_cast<int>((u->comando - cmds) / 0x54);
    std::string nome;
    if (ci >= 0 && p.id < 94) {
        const std::uint32_t nomes = r32(kNomes + 4u * p.id);
        if (nomes >= 0x8F3D00 && nomes <= 0x940000) nome = texto_em(r32(nomes + 4u * ci));
    }
    GolpeAgora g;
    const bool agora = golpe_agora(l, g) && g.golpe == u->golpe;
    ImGui::Text("Último golpe: %s%s comando #%d, golpe #%d, animação %s (%d quadros)", nome.c_str(), nome.empty() ? "" : " -", ci, u->indice, u->anim.c_str(),
                u->quadros);
    ImGui::TextDisabled("As mudanças valem na hora; \"Salvar\" guarda para as próximas sessões; \"Desfazer\" volta como era.");
    // velocidade da animacao do golpe: golpe +0x06 (0x100 = normal)
    {
        const std::uint32_t q = r32(vivo ? vivo + 4 : fixo + 4);
        float vel = static_cast<float>(q >> 16) / 256.0f;
        ImGui::SetNextItemWidth(160);
        if (ImGui::DragFloat("Velocidade da animação", &vel, 0.01f, 0.1f, 4.0f, "%.2fx")) {
            const std::uint32_t v = static_cast<std::uint32_t>(std::clamp(vel, 0.1f, 4.0f) * 256.0f + 0.5f);
            gravar32(p.id, fixo + 4, vivo ? vivo + 4 : 0, (r32(fixo + 4) & 0xFFFFu) | (v << 16));
        }
        ImGui::SetItemTooltip("1.00x = normal. Mais alto = o movimento fica mais rápido.\nOs quadros do acerto contam o tempo do golpe, não a animação:\n"
                              "depois de mudar a velocidade, confira de novo em que quadros ele machuca.");
    }
    for (int k = 0; k < 2; ++k) {
        const std::uint32_t off = k ? 0x34u : 0x1Cu;
        Acerto a;
        if (!ler_acerto((vivo ? vivo : fixo) + off, a)) continue;
        ImGui::PushID(k);
        ImGui::SeparatorText(k ? "Segundo acerto (o golpe machuca duas vezes)" : "Quadros em que o golpe machuca");
        faixa_de_quadros(p.id, fixo + off + 4, vivo ? vivo + off + 4 : 0, u->quadros, agora ? g.quadro : -1);
        ImGui::SetNextItemWidth(160);
        float raio = a.raio;
        if (ImGui::DragFloat("Raio", &raio, 1.0f, 1.0f, 3000.0f, "%.0f")) gravarf(p.id, fixo + off + 8, vivo ? vivo + off + 8 : 0, raio);
        ImGui::SetItemTooltip("Tamanho da bola de acerto.");
        ImGui::SameLine();
        escolha_osso(p.id, fixo + off + 0xC, vivo ? vivo + off + 0xC : 0);
        ImGui::PopID();
    }
}

void ui() {
    static std::vector<Personagem> lista;
    static int contagem = 0;
    if (lista.empty() || ++contagem % 120 == 0) lista = listar();
    lab_acompanhar();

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

    // ao abrir com F1 numa luta: ja escolhe quem esta lutando (se o escolhido nao estiver)
    static bool abrir_golpe = false;
    if (g_escolher_lutador.exchange(false) && !g_na_luta.empty()) {
        bool esta = false;
        for (const Lutador &l : g_na_luta) esta = esta || l.id == g_sel;
        if (!esta) g_sel = g_na_luta.front().id;
        abrir_golpe = true;
    }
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
    // atalhos: um botao para cada personagem que esta na luta
    for (const Lutador &l : g_na_luta) {
        const std::string arq = texto_em(r32(l.ficha + 0x08), 24);
        if (arq.size() < 4) continue;
        ImGui::SameLine();
        ImGui::PushID(static_cast<int>(l.obj));
        const bool este = l.id == g_sel;
        if (este) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.5f, 0.25f, 1.0f));
        if (ImGui::SmallButton(arq.substr(1, 3).c_str())) g_sel = l.id;
        if (este) ImGui::PopStyleColor();
        ImGui::SetItemTooltip("Está na luta agora: clique para ver este personagem.");
        ImGui::PopID();
    }
    ImGui::SameLine();
    ImGui::Checkbox("Só os que têm nome", &g_so_com_nome);
    ImGui::SameLine();
    ImGui::Checkbox("Avançado", &g_avancado);
    ImGui::SetItemTooltip("Mostra os detalhes de cada golpe (osso, quadros, animação) e o Laboratório.");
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
    ImGui::SameLine();
    if (ImGui::Button("Voltar ao original")) ImGui::OpenPopup("voltar");
    ImGui::SetItemTooltip("Tira tudo o que você mudou neste personagem (salvo ou não), inclusive os golpes trazidos de outros.");
    if (ImGui::BeginPopup("voltar")) {
        ImGui::Text("Tirar todas as mudanças do %s, inclusive as salvas?", p->cod.c_str());
        ImGui::TextDisabled("O arquivo golpes-%s.patch vira .off (dá para trazer de volta tirando o .off).", p->cod.c_str());
        if (ImGui::Button("Sim, voltar ao original")) {
            voltar_ao_original(*p);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancelar")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (g_lab.load() == 1) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.5f, 0.8f, 1.0f, 1.0f), "Montando...");
    }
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

    secao_habilidades(*p);
    if (abrir_golpe) {
        ImGui::SetNextItemOpen(true);
        abrir_golpe = false;
    }
    secao_golpe_ao_vivo(*p);
    if (g_avancado) {
        secao_laboratorio(*p, lista);
    } else {
        mostrar_avisos(p->cod);
    }

    const ImGuiTableFlags tf = ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable |
                               ImGuiTableFlags_SizingStretchProp;
    if (ImGui::BeginTable("comandos", g_avancado ? 11 : 8, tf, ImVec2(0, 0))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 34);
        ImGui::TableSetupColumn("Nome", ImGuiTableColumnFlags_WidthStretch, 2.2f);
        ImGui::TableSetupColumn("Tipo", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Botões", ImGuiTableColumnFlags_WidthStretch, 2.6f);
        ImGui::TableSetupColumn("Dano", ImGuiTableColumnFlags_WidthStretch, 0.9f);
        ImGui::TableSetupColumn("Avanço", ImGuiTableColumnFlags_WidthStretch, 0.9f);
        ImGui::TableSetupColumn("Alcance", ImGuiTableColumnFlags_WidthStretch, 0.9f);
        if (g_avancado) {
            ImGui::TableSetupColumn("Acerta com", ImGuiTableColumnFlags_WidthStretch, 1.3f);
            ImGui::TableSetupColumn("Quadros", ImGuiTableColumnFlags_WidthStretch, 0.8f);
            ImGui::TableSetupColumn("Animação", ImGuiTableColumnFlags_WidthStretch, 1.6f);
        }
        ImGui::TableSetupColumn("Trocar", ImGuiTableColumnFlags_WidthFixed, 70);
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
            if (const auto tr = g_trocas.find({p->id, i}); tr != g_trocas.end()) {
                if (!nome.empty()) ImGui::SameLine();
                ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1.0f), "%s %s", g_simbolos ? "→" : "->", tr->second.c_str());
            }
            ImGui::TableNextColumn();
            bool no_ar = false;
            const std::string b = botoes(cmds, n, i, no_ar);
            ImGui::TextUnformatted(tipo(c).c_str());
            ImGui::TableNextColumn();
            if (no_ar) ImGui::TextColored(ImVec4(0.55f, 0.75f, 1.0f, 1.0f), "no ar: %s", b.c_str());
            else ImGui::TextUnformatted(b.c_str());
            escolha_direcao(p->id, cmds, cmds_vivos, n, i);
            ImGui::TableNextColumn();
            campo_float("##dano", p->id, c + 0x24, na_copia(c + 0x24, cmds, cmds_vivos), kFatorDano, 0.1f, 999.0f, "Dano (como no contador do modo treino).");
            ImGui::TableNextColumn();
            if (ataque) campo_float("##avanco", p->id, ataque + 0x0C, na_copia(ataque + 0x0C, golpes, golpes_vivos), 1.0f, 1.0f, 2000.0f, "Quanto o personagem anda para frente durante o golpe.");
            else ImGui::TextDisabled("-");
            ImGui::TableNextColumn();
            if (ataque) campo_float("##raio", p->id, ataque + 0x24, na_copia(ataque + 0x24, golpes, golpes_vivos), 1.0f, 1.0f, 3000.0f, "Tamanho da bola de acerto (raio).");
            else ImGui::TextDisabled("-");
            if (g_avancado) {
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
            }
            ImGui::TableNextColumn();
            if (ataque && (in & 0x1)) botao_trocar(*p, i, lista);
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
bool desenhando() { return g_aberto.load(std::memory_order_relaxed) || g_bolas.load(std::memory_order_relaxed); }
void alternar_bolas() { g_bolas = !g_bolas.load(); }

void alternar() {
    const bool novo = !g_aberto.load();
    g_aberto = novo;
    if (novo) g_escolher_lutador = true;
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

    // com o painel fechado (so as bolas de acerto) o cursor fica com o jogo
    io.MouseDrawCursor = g_aberto.load();
    ImGui::NewFrame();
    // um erro dentro do painel fecha o painel; o jogo continua
    ImGuiErrorRecoveryState estado;
    ImGui::ErrorRecoveryStoreState(&estado);
    try {
        const bool bolas = g_bolas.load();
        std::vector<Lutador> lut;
        if (bolas || g_aberto.load()) {
            lut = lutadores_na_luta();
            acompanhar(lut);
        }
        g_na_luta = lut;
        if (g_aberto.load()) ui();
        if (bolas) desenhar_bolas(lut, w, h);
    } catch (...) {
        ImGui::ErrorRecoveryTryToRecoverState(&estado);
        g_aberto = false;
        g_bolas = false;
        g_msg = "O painel teve um erro e foi fechado. Pode abrir de novo com F1.";
    }
    ImGui::Render();
    return ImGui::GetDrawData();
}

}
