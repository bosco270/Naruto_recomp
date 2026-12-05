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
    const std::string fim = e == 2 ? "Pronto! Use \"Recomeçar a luta\" (modo treino) ou volte para a seleção e escolha o personagem de novo."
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
    // a copia da ficha no objeto (+0x90.. = ficha +0x04..): o nome do arquivo do modelo nao muda (a lista de
    // golpes pode ter ido para a memoria extra depois que a luta comecou)
    if (!na_ram(f) || r32(obj + 0x94) != r32(f + 0x08)) return false;
    const std::uint32_t m = r32(obj + 0xE6C);
    if (!na_ram(m) || !na_ram(r32(m + 0x98))) return false;
    l = {obj, static_cast<int>(id), f};
    return true;
}

// ---- gerente da luta (mapa do UN5 Modding Workshop, de Matheus Silva / NarutimateModding; conferido
// nas fotos de 03/12): 0x617EF0 - 0x1F0 -> gerente: +0x0C modo (3 = treino), +0x4C/+0x74 personagem do
// jogador 1/2, +0x50/+0x78 personagem pedido para a proxima luta, +0x60 marca de carga, +0x98/+0x9A cenario
// atual/proximo, +0x9FF ajudante automatico, +0xDE4/+0xDE8 objeto do lutador 1/2.
// 0x617EF0 - 0x1D0 -> estado da cena (0xF = luta andando; 0x18 = recomecar a luta).
// 0x617EF0 - 0x1EC -> 0xC durante um ultimate.
constexpr std::uint32_t kGlobal = 0x617EF0;
std::uint32_t gerente() {
    const std::uint32_t g = r32(kGlobal - 0x1F0) & 0x1FFFFFFFu;
    return na_ram(g) && na_ram(g + 0xA00) ? g : 0;
}
bool no_treino() {
    const std::uint32_t g = gerente();
    return g && r32(g + 0xC) == 3;
}
bool luta_andando() {
    const std::uint32_t c = r32(kGlobal - 0x1D0) & 0x1FFFFFFFu;
    return na_ram(c) && r32(c) == 0xF;
}
bool em_ultimate() {
    const std::uint32_t a = r32(kGlobal - 0x1EC) & 0x1FFFFFFFu;
    return na_ram(a) && ps2::ld8(a) == 0xC;
}

// recomeca a luta do treino com os mesmos personagens e cenario: o jogo carrega os personagens de
// novo (comandos, golpes e o arquivo de animacoes que o Laboratorio montou)
std::string reiniciar_luta() {
    const std::uint32_t g = gerente(), c = r32(kGlobal - 0x1D0) & 0x1FFFFFFFu;
    if (!g || !no_treino()) return "Recomeçar a luta só funciona no modo treino.";
    if (!luta_andando() || r32(g + 0x60) == 0) return "Espere a luta começar.";
    if (em_ultimate()) return "Espere o ultimate terminar.";
    if (ps2::pausado()) ps2::pausar(false);
    ps2::st32(g + 0x50, r32(g + 0x4C));
    ps2::st32(g + 0x78, r32(g + 0x74));
    ps2::st8(g + 0x9A, ps2::ld8(g + 0x98));  // mesmo cenario
    ps2::st32(g + 0x60, 0);
    const std::uint32_t ajuda = r32(kGlobal + 0xC0) & 0x1FFFFFFFu;  // sem o ajudante automatico
    if (na_ram(ajuda)) {
        ps2::st32(ajuda + 4, 0);
        ps2::st32(ajuda + 8, 0);
    }
    ps2::st8(g + 0x9FF, 0);
    ps2::st32(c, 0x18);
    return "Recomeçando a luta: os personagens são carregados de novo.";
}

std::vector<Lutador> lutadores_na_luta() {
    std::vector<Lutador> v;
    auto um = [&](std::uint32_t obj) {
        for (const Lutador &x : v)
            if (x.obj == obj) return;
        Lutador l;
        if (v.size() < 4 && lutador_valido(obj, l)) v.push_back(l);
    };
    if (const std::uint32_t g = gerente(); g && luta_andando()) {  // jogador 1 e jogador 2, nesta ordem
        um(r32(g + 0xDE4) & 0x1FFFFFFFu);
        um(r32(g + 0xDE8) & 0x1FFFFFFFu);
    }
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

// ultimo golpe com acerto visto em cada personagem e o golpe escolhido no estudio
struct Ultimo {
    std::uint32_t obj = 0, golpe = 0;  // golpe = o que esta escolhido no estudio (copia viva)
    std::uint32_t comando = 0;
    int acerto = 0;                    // 0 = primeiro bloco, 1 = segundo
};
std::map<int, Ultimo> g_ultimo;
std::vector<Lutador> g_na_luta;              // lutadores achados neste quadro (painel ou bolas ligados)
std::atomic<bool> g_escolher_lutador{false};  // F1 acabou de abrir: escolher quem esta lutando
bool g_seguir = true;                         // o estudio pula para cada golpe novo que o lutador faz
bool g_estudio = true;                        // janela do estudio aberta junto com o F1
bool g_lista = true;                          // janela grande da ferramenta (lista de golpes) junto com o estudio
int g_lutador_estudio = -1;                   // id do lutador mostrado no estudio

void acompanhar(const std::vector<Lutador> &lut) {
    for (const Lutador &l : lut) {
        GolpeAgora g;
        if (!golpe_agora(l, g) || g.n == 0) continue;
        Ultimo &u = g_ultimo[l.id];
        if (!g_seguir && u.obj == l.obj && u.golpe) continue;
        if (u.golpe != g.golpe) u.acerto = 0;
        u.obj = l.obj;
        u.golpe = g.golpe;
        u.comando = g.comando;
    }
}

// golpes em sequencia de um comando (copia viva): do primeiro (+0x50) ate o golpe de fim (0xFFFF)
std::vector<std::uint32_t> golpes_do_comando(std::uint32_t comando) {
    std::vector<std::uint32_t> v;
    if (!na_ram(comando)) return v;
    std::uint32_t g = r32(comando + 0x50);
    while (na_ram(g) && (r32(g) & 0xFFFF) != 0xFFFF && v.size() < 24) {
        v.push_back(g);
        g += 0x4C;
    }
    return v;
}

int indice_do_golpe(const Lutador &l, std::uint32_t golpe) {
    const std::uint32_t ng = r32(l.ficha + 0x38);
    for (std::uint32_t base : {r32(l.obj + 0xCC), r32(l.ficha + 0x40), r32(l.ficha + 0x3C)})
        if (na_ram(base) && golpe >= base && (golpe - base) % 0x4C == 0 && (golpe - base) / 0x4C < ng) return static_cast<int>((golpe - base) / 0x4C);
    return -1;
}

// animacao que o golpe toca (golpe +0x00, parte baixa) e quantos quadros ela tem
int quadros_do_golpe(const Lutador &l, std::uint32_t golpe, std::string *nome) {
    const std::uint32_t lista = r32(l.obj + 0xB84), i = r32(golpe) & 0xFFFF;
    if (!na_ram(lista) || i > 1024) return 0;
    const std::uint32_t a = r32(lista + 4 * i);
    if (!na_ram(a)) return 0;
    if (nome) *nome = texto_em(r32(a), 32);
    const std::uint32_t q = r32(a + 0xC);
    return q > 0 && q < 2000 ? static_cast<int>(q) : 0;
}

// duracao do golpe no tempo do jogo: a animacao anda na velocidade do golpe (+0x06, 0x100 = 1x)
int duracao_do_golpe(const Lutador &l, std::uint32_t golpe) {
    const int q = quadros_do_golpe(l, golpe, nullptr);
    std::uint32_t vel = r32(golpe + 4) >> 16;
    if (vel == 0 || vel > 0x1000) vel = 0x100;
    return q > 0 ? std::clamp(static_cast<int>((q * 256 + vel - 1) / vel), 1, 600) : 0;
}

// ---- medidor de quadros (como o "frame meter" do Street Fighter 6):
// verde = inicio (ainda nao machuca), vermelho = machucando (laranja: segundo acerto),
// azul = recuperacao (ja nao machuca), contorno branco = quadro de agora
constexpr ImU32 kVerde = IM_COL32(60, 170, 90, 255), kVermelho = IM_COL32(225, 55, 55, 255), kLaranja = IM_COL32(245, 150, 40, 255),
                kAzul = IM_COL32(60, 110, 215, 255), kCinza = IM_COL32(70, 70, 80, 255);

struct Faixas {
    int n = 0;                     // quadros do golpe
    int ini[2] = {-1, -1}, fim[2] = {-1, -1};
    int primeiro = -1, ultimo = -1;  // primeiro e ultimo quadro que machuca
};

Faixas faixas_do_golpe(const Lutador &l, std::uint32_t golpe) {
    Faixas f;
    f.n = duracao_do_golpe(l, golpe);
    for (int k = 0; k < 2; ++k) {
        Acerto a;
        if (!ler_acerto(golpe + (k ? 0x34u : 0x1Cu), a)) continue;
        f.ini[k] = a.todos ? 0 : a.ini;
        f.fim[k] = a.todos || a.fim < 0 ? std::max(f.n - 1, f.ini[k]) : a.fim;
        f.primeiro = f.primeiro < 0 ? f.ini[k] : std::min(f.primeiro, f.ini[k]);
        f.ultimo = std::max(f.ultimo, f.fim[k]);
    }
    if (f.n <= 0) f.n = std::max(f.ultimo + 6, 12);
    f.n = std::max(f.n, f.ultimo + 1);
    return f;
}

ImU32 cor_do_quadro(const Faixas &f, int i) {
    if (i >= f.ini[1] && i <= f.fim[1] && f.ini[1] >= 0) return kLaranja;
    if (i >= f.ini[0] && i <= f.fim[0] && f.ini[0] >= 0) return kVermelho;
    if (f.primeiro < 0 || i < f.primeiro) return kVerde;
    return kAzul;
}

void desenhar_medidor(ImDrawList *dl, ImVec2 p0, float cel, float alto, const Faixas &f, int agora, bool numeros) {
    for (int i = 0; i < f.n; ++i) {
        const ImVec2 a(p0.x + cel * i, p0.y), b(p0.x + cel * (i + 1) - 1, p0.y + alto);
        dl->AddRectFilled(a, b, cor_do_quadro(f, i), cel > 8 ? 2.0f : 0.0f);
        if (i == agora) dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(b.x + 1, b.y + 1), IM_COL32(255, 255, 255, 255), 2.0f, 0, 2.5f);
        if (numeros && (i % 5 == 0 || i == f.n - 1)) {
            char t[8];
            std::snprintf(t, sizeof t, "%d", i);
            dl->AddText(ImVec2(a.x, b.y + 2), IM_COL32(210, 210, 210, 255), t);
        }
    }
}

std::string resumo_faixas(const Faixas &f) {
    char s[200];
    if (f.primeiro < 0) {
        std::snprintf(s, sizeof s, "Esta parte do golpe não machuca (%d quadros).", f.n);
        return s;
    }
    std::string r = "Início: " + std::to_string(f.primeiro) + " quadros";
    for (int k = 0; k < 2; ++k) {
        if (f.ini[k] < 0) continue;
        std::snprintf(s, sizeof s, "   ·   %s: quadro %d a %d", k ? "2º acerto" : "Machuca", f.ini[k], f.fim[k]);
        r += s;
    }
    std::snprintf(s, sizeof s, "   ·   Recuperação: %d   ·   Total: %d quadros", std::max(0, f.n - f.ultimo - 1), f.n);
    return r + s;
}

// ---- mexer direto na tela (painel aberto): borda da bola = tamanho; arrastar a bola ate uma junta =
// prender a bola naquela parte do corpo; clicar numa junta do esqueleto = o mesmo
struct Junta {
    ImVec2 p;
    const Osso *osso;
};

std::vector<Junta> juntas_na_tela(const Tela &t, std::uint32_t obj) {
    std::vector<Junta> v;
    const std::uint32_t m = r32(obj + 0xE6C), lista = r32(m + 0x98);
    if (!na_ram(lista)) return v;
    std::uint32_t n = r32(m + 0x9C) & 0xFFFFu;
    if (n == 0 || n > 128) n = 128;
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::uint32_t no = r32(lista + 4 * i);
        if (!na_ram(no) || !na_ram(no + 0x90)) break;
        const std::string nome = texto_em(r32(no + 0x90), 48);
        for (const Osso &o : kOssos) {
            if (!*o.nome || nome != o.nome || texto_em(o.texto, 48) != o.nome) continue;
            ImVec2 p;
            if (projetar(t, rf(no + 0x30), rf(no + 0x34), rf(no + 0x38), p)) v.push_back({p, &o});
        }
    }
    return v;
}

struct Arraste {
    int modo = 0;  // 0 nada, 1 tamanho, 2 mover (deslocamento; soltar numa junta prende nela)
    std::uint32_t campo = 0, copia = 0;  // modo 1: raio; modo 2: o bloco de acerto (fixo e vivo)
    int id = 0;
    float raio0 = 0, dist0 = 1;
    float x0 = 0, z0 = 0, frente0 = 0, alto0 = 0, olha = 1;
};

// ponto da tela -> ponto do mundo no plano de profundidade y (o choque do jogo e no plano x/altura)
bool desprojetar(const Tela &t, ImVec2 p, float y, float &x, float &z) {
    const float gx = t.x0 + (p.x - t.ox) / t.w * (t.x1 - t.x0), gy = t.y0 + (p.y - t.oy) / t.h * (t.y1 - t.y0);
    const float *m = t.m;
    const float a11 = m[0] - gx * m[3], a12 = m[8] - gx * m[11], b1 = gx * (y * m[7] + m[15]) - (y * m[4] + m[12]);
    const float a21 = m[1] - gy * m[3], a22 = m[9] - gy * m[11], b2 = gy * (y * m[7] + m[15]) - (y * m[5] + m[13]);
    const float det = a11 * a22 - a12 * a21;
    if (std::fabs(det) < 1e-9f) return false;
    x = (b1 * a22 - a12 * b2) / det;
    z = (a11 * b2 - b1 * a21) / det;
    return std::isfinite(x) && std::isfinite(z);
}
Arraste g_arraste;

void mexer_na_tela(const Tela &t, ImDrawList *dl) {
    const auto it = g_ultimo.find(g_lutador_estudio);
    if (it == g_ultimo.end()) return;
    const Ultimo &u = it->second;
    Lutador l;
    if (!lutador_valido(u.obj, l) || !u.golpe) return;
    const std::uint32_t bloco = u.golpe + (u.acerto ? 0x34u : 0x1Cu);
    Acerto a;
    if (!ler_acerto(bloco, a)) return;
    float c[3];
    if (!centro_da_bola(l, a, c)) return;
    ImVec2 centro, borda;
    if (!projetar(t, c[0], c[1], c[2], centro) || !projetar(t, c[0] + a.raio, c[1], c[2], borda)) return;
    const float rt = std::max(4.0f, std::hypot(borda.x - centro.x, borda.y - centro.y));
    // a bola escolhida, sempre visivel com o estudio aberto (tracejado branco)
    desenhar_circulo(dl, t, c, a.raio, IM_COL32(255, 255, 255, 170), 0, 1.5f);
    const ImGuiIO &io = ImGui::GetIO();
    const std::uint32_t fixo = r32(l.ficha + 0x3C) + 0x4C * static_cast<std::uint32_t>(std::max(0, indice_do_golpe(l, u.golpe)));
    const std::uint32_t off = bloco - u.golpe;
    const std::uint32_t vivo = u.golpe != fixo ? u.golpe : 0;
    const float d = std::hypot(io.MousePos.x - centro.x, io.MousePos.y - centro.y);
    const bool livre = !io.WantCaptureMouse;  // o mouse nao esta em cima de uma janela do painel
    std::vector<Junta> juntas;
    if (livre || g_arraste.modo == 2) juntas = juntas_na_tela(t, l.obj);
    const Junta *perto = nullptr;
    for (const Junta &j : juntas)
        if (std::hypot(io.MousePos.x - j.p.x, io.MousePos.y - j.p.y) < 14 && (!perto || std::hypot(io.MousePos.x - j.p.x, io.MousePos.y - j.p.y) < std::hypot(io.MousePos.x - perto->p.x, io.MousePos.y - perto->p.y)))
            perto = &j;
    if (g_arraste.modo == 0 && livre) {
        const char *dica = nullptr;
        if (std::fabs(d - rt) < 7) {
            dica = "Arraste a borda para mudar o tamanho da bola";
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            if (ImGui::IsMouseClicked(0)) g_arraste = {1, fixo + off + 8, vivo ? vivo + off + 8 : 0, l.id, a.raio, std::max(rt, 4.0f)};
        } else if (d < rt - 7) {
            dica = "Arraste para mover a bola. Solte em cima de uma junta para prendê-la nessa parte do corpo";
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            float x0, z0;
            if (ImGui::IsMouseClicked(0) && desprojetar(t, io.MousePos, c[1], x0, z0)) {
                const float olha = std::sin(rf(l.obj + 0x48));
                g_arraste = {2, fixo + off, vivo ? vivo + off : 0, l.id, 0, 0, x0, z0, a.frente, a.alto, std::fabs(olha) > 0.1f ? olha : 1.0f};
            }
        } else if (perto) {
            dica = "Clique para prender a bola nesta parte do corpo";
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsMouseClicked(0)) gravar32(l.id, fixo + off + 0xC, vivo ? vivo + off + 0xC : 0, perto->osso->texto);
        }
        if (dica) ImGui::SetTooltip("%s%s%s", dica, perto ? "\n" : "", perto ? perto->osso->pt : "");
    }
    if (g_arraste.modo == 1) {
        const float r = std::clamp(g_arraste.raio0 * d / g_arraste.dist0, 5.0f, 3000.0f);
        gravarf(g_arraste.id, g_arraste.campo, g_arraste.copia, std::round(r));
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        ImGui::SetTooltip("Raio %.0f", r);
    } else if (g_arraste.modo == 2) {
        // golpe +0x2C/+0x30 (bloco +0x10/+0x14): posicao da bola em relacao ao osso (frente, altura)
        float x1, z1;
        const std::uint32_t b = g_arraste.campo, bv = g_arraste.copia;
        if (perto) {
            dl->AddCircle(perto->p, 9, IM_COL32(120, 255, 160, 255), 16, 3.0f);
            ImGui::SetTooltip("Soltar aqui: a bola fica presa em %s", perto->osso->pt);
        } else if (desprojetar(t, io.MousePos, c[1], x1, z1)) {
            const float frente = std::round(g_arraste.frente0 + (x1 - g_arraste.x0) / g_arraste.olha);
            const float alto = std::round(g_arraste.alto0 + (z1 - g_arraste.z0));
            gravarf(g_arraste.id, b + 0x10, bv ? bv + 0x10 : 0, frente);
            gravarf(g_arraste.id, b + 0x14, bv ? bv + 0x14 : 0, alto);
            ImGui::SetTooltip("Para a frente %.0f   Para cima %.0f\n(solte numa junta para prender a bola nela)", frente, alto);
        }
        if (ImGui::IsMouseReleased(0) && perto) {
            gravar32(g_arraste.id, b + 0xC, bv ? bv + 0xC : 0, perto->osso->texto);
            gravarf(g_arraste.id, b + 0x10, bv ? bv + 0x10 : 0, 0.0f);
            gravarf(g_arraste.id, b + 0x14, bv ? bv + 0x14 : 0, 0.0f);
        }
    }
    // com o arraste para outra junta, as juntas aparecem mesmo sem o esqueleto ligado
    if (g_arraste.modo == 2 || (livre && !g_esqueleto && d < rt)) for (const Junta &j : juntas) dl->AddCircleFilled(j.p, 3.5f, IM_COL32(255, 255, 255, 220));
    if (!ImGui::IsMouseDown(0)) g_arraste.modo = 0;
}

void desenhar_bolas(const std::vector<Lutador> &lut, float W, float H, bool mostrar, bool editar) {
    const Tela t = tela_do_jogo(W, H);
    if (!t.ok) return;
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    float y_texto = t.oy + 8;
    if (ps2::pausado() || ps2::lento() > 1) {
        char aviso[96];
        if (ps2::pausado()) std::snprintf(aviso, sizeof aviso, "PAUSADO   F3 continua   F4 anda um quadro");
        else std::snprintf(aviso, sizeof aviso, "CÂMERA LENTA 1/%d", ps2::lento());
        dl->AddRectFilled(ImVec2(t.ox + 6, y_texto - 2), ImVec2(t.ox + 14 + ImGui::CalcTextSize(aviso).x, y_texto + ImGui::GetTextLineHeight() + 2),
                          IM_COL32(120, 20, 20, 200), 4.0f);
        dl->AddText(ImVec2(t.ox + 10, y_texto), IM_COL32(255, 255, 255, 255), aviso);
    }
    if (!mostrar) {
        if (editar) mexer_na_tela(t, dl);
        return;
    }
    // medidores de quadros no pe da tela, um por lutador
    float y_medidor = t.oy + t.h * 0.80f - 22.0f * static_cast<float>(lut.size());
    for (const Lutador &l : lut) {
        GolpeAgora g;
        const bool tem = golpe_agora(l, g);
        const std::string arq = texto_em(r32(l.ficha + 0x08), 24);
        const std::string cod = arq.size() >= 4 ? arq.substr(1, 3) : std::string("?");
        if (tem) {
            const Faixas f = faixas_do_golpe(l, g.golpe);
            const float cel = std::clamp((t.w * 0.5f) / static_cast<float>(std::max(f.n, 1)), 5.0f, 16.0f);
            const float larg = cel * static_cast<float>(f.n), x0 = t.ox + (t.w - larg) * 0.5f;
            const ImVec2 p0(x0, y_medidor);
            dl->AddRectFilled(ImVec2(x0 - 50, y_medidor - 4), ImVec2(x0 + larg + 6, y_medidor + 18), IM_COL32(0, 0, 0, 150), 4.0f);
            dl->AddText(ImVec2(x0 - 44, y_medidor - 2), IM_COL32(255, 255, 255, 230), cod.c_str());
            desenhar_medidor(dl, p0, cel, 14.0f, f, g.quadro, false);
        }
        y_medidor += 22.0f;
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
                cor = IM_COL32(120, 230, 140, 220);  // verde: ainda vai machucar (como o inicio no medidor)
            } else {
                cor = IM_COL32(110, 150, 230, 150);  // azul: ja passou (recuperacao)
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
    if (editar) mexer_na_tela(t, dl);
}

// ---- estudio, aba Animacao (6C e 6D): cortar e emendar a animacao do golpe pelo painel.
// Vira uma linha "kkw: ANM_alvo=ANM_a[0-5]+ANM_b[3-13]" no mods\laboratorio.txt; o laboratorio.py troca
// os quadros da animacao alvo dentro do arquivo do personagem (o nome nao muda: o golpe continua achando)
// e o jogo pega a nova quando o personagem e escolhido de novo.
struct AnimDoLutador {
    std::string nome;
    int quadros;
};

std::vector<AnimDoLutador> animacoes_do_lutador(const Lutador &l) {
    std::vector<AnimDoLutador> v;
    const std::uint32_t nomes = r32(l.ficha + 0x48), n = r32(l.ficha + 0x44), prontas = r32(l.obj + 0xB84);
    if (!na_ram(nomes) || n > 1024) return v;
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::string nome = texto_em(r32(nomes + 4 * i), 40);
        if (nome.rfind("ANM_", 0) != 0) continue;
        int q = 0;
        if (na_ram(prontas)) {
            const std::uint32_t a = r32(prontas + 4 * i);
            if (na_ram(a) && r32(a + 0xC) < 2000) q = static_cast<int>(r32(a + 0xC));
        }
        if (std::none_of(v.begin(), v.end(), [&](const AnimDoLutador &x) { return x.nome == nome; })) v.push_back({nome, q});
    }
    return v;
}

std::string anim_do_golpe(const Lutador &l, std::uint32_t golpe) {
    const std::uint32_t nomes = r32(l.ficha + 0x48), i = r32(golpe) & 0xFFFF;
    if (!na_ram(nomes) || i >= r32(l.ficha + 0x44)) return {};
    return texto_em(r32(nomes + 4 * i), 40);
}

struct Pedaco {
    std::string anim;
    int ini = 0, fim = 0;
};

// a edicao que a receita ja tem para esta animacao ("" = nenhuma)
std::string edicao_na_receita(const std::string &cod, const std::string &alvo) {
    if (!g_rec_lida) ler_receita();
    for (const std::string &item : g_receita[cod])
        if (item.compare(0, alvo.size() + 1, alvo + "=") == 0) return item;
    return {};
}

std::vector<Pedaco> ler_pedacos(const std::string &item) {
    std::vector<Pedaco> v;
    std::string resto = item.substr(item.find('=') + 1);
    std::size_t p = 0;
    while (p < resto.size()) {
        const std::size_t mais = resto.find('+', p);
        const std::string s = resto.substr(p, mais == std::string::npos ? std::string::npos : mais - p);
        const std::size_t a = s.find('['), h = s.find('-', a), f = s.find(']', h);
        if (a != std::string::npos && h != std::string::npos && f != std::string::npos)
            v.push_back({s.substr(0, a), std::atoi(s.substr(a + 1, h - a - 1).c_str()), std::atoi(s.substr(h + 1, f - h - 1).c_str())});
        if (mais == std::string::npos) break;
        p = mais + 1;
    }
    return v;
}

// quadros do acerto (tempo do golpe) depois de cortar: o que era o quadro q da animacao vira q - desloc
// (desloc = quantos quadros do comeco sairam desde a ultima montagem; negativo = voltaram)
std::string ajustar_acertos(const Lutador &l, std::uint32_t fixo, std::uint32_t vivo, int desloc, int total) {
    if (desloc == 0) return {};
    std::uint32_t vel = r32(fixo + 4) >> 16;
    if (vel == 0 || vel > 0x1000) vel = 0x100;
    std::string msg;
    for (std::uint32_t off : {0x1Cu, 0x34u}) {
        Acerto a;
        if (!ler_acerto(fixo + off, a) || a.todos) continue;
        auto ajusta = [&](int t) {
            const float q = static_cast<float>(t) * static_cast<float>(vel) / 256.0f;  // quadro da animacao
            const float nq = std::clamp(q - static_cast<float>(desloc), 0.0f, static_cast<float>(std::max(total - 1, 0)));
            return static_cast<int>(std::lround(nq * 256.0f / static_cast<float>(vel)));
        };
        const int ni = ajusta(a.ini), nf = a.fim < 0 ? -1 : std::max(ni, ajusta(a.fim));
        if (ni == a.ini && nf == a.fim) continue;
        const std::uint32_t v = static_cast<std::uint32_t>(ni) | (nf < 0 ? (r32(fixo + off + 4) & 0xFFFF0000u) : (static_cast<std::uint32_t>(nf) << 16));
        gravar32(l.id, fixo + off + 4, vivo ? vivo + off + 4 : 0, v);
        char t[96];
        std::snprintf(t, sizeof t, " Acerto ajustado: quadros %d a %d viraram %d a %d.", a.ini, a.fim, ni, nf);
        msg += t;
    }
    return msg;
}

bool combo_animacao(const char *rotulo, std::string &escolhida, const std::vector<AnimDoLutador> &lista) {
    bool mudou = false;
    ImGui::SetNextItemWidth(230);
    if (ImGui::BeginCombo(rotulo, escolhida.empty() ? "(escolha)" : escolhida.c_str() + 4)) {
        static char filtro[32] = "";
        ImGui::SetNextItemWidth(200);
        ImGui::InputTextWithHint("##filtro", "buscar...", filtro, sizeof filtro);
        for (const AnimDoLutador &a : lista) {
            if (*filtro && a.nome.find(filtro) == std::string::npos) continue;
            char r[64];
            std::snprintf(r, sizeof r, "%s  (%d quadros)", a.nome.c_str() + 4, a.quadros);
            if (ImGui::Selectable(r, a.nome == escolhida)) {
                escolhida = a.nome;
                mudou = true;
            }
        }
        ImGui::EndCombo();
    }
    return mudou;
}

int quadros_de(const std::vector<AnimDoLutador> &lista, const std::string &nome) {
    for (const AnimDoLutador &a : lista)
        if (a.nome == nome) return a.quadros;
    return 0;
}

void secao_animacao(const Lutador &l, const std::string &cod, std::uint32_t golpe, std::uint32_t fixo, std::uint32_t vivo) {
    const std::string alvo = anim_do_golpe(l, golpe);
    if (alvo.rfind("ANM_p", 0) != 0) {
        ImGui::TextDisabled("A animação deste golpe é uma das gerais do jogo (%s): não dá para editar.", alvo.c_str());
        return;
    }
    const std::vector<AnimDoLutador> lista = animacoes_do_lutador(l);
    // o que esta na tela: comeca pela receita (se ja tem edicao) ou pela animacao inteira
    static std::string de_quem;
    static Pedaco p1, p2;
    static bool emendar = false;
    const std::string atual = edicao_na_receita(cod, alvo);
    if (de_quem != cod + alvo) {
        de_quem = cod + alvo;
        const std::vector<Pedaco> v = atual.empty() ? std::vector<Pedaco>{} : ler_pedacos(atual);
        p1 = v.empty() ? Pedaco{alvo, 0, std::max(0, quadros_de(lista, alvo) - 1)} : v[0];
        emendar = v.size() > 1;
        p2 = v.size() > 1 ? v[1] : Pedaco{};
    }
    ImGui::TextWrapped("Monte a animação deste golpe com pedaços: um trecho de uma animação e, se quiser, depois um trecho de outra. "
                       "A animação %s é trocada dentro do arquivo do %s (os outros golpes que usam ela mudam junto).",
                       alvo.c_str() + 4, cod.c_str());
    if (!atual.empty()) ImGui::TextColored(ImVec4(0.6f, 0.9f, 0.6f, 1.0f), "Editada: %s", atual.substr(atual.find('=') + 1).c_str());
    auto pedaco = [&](const char *titulo, Pedaco &p) {
        ImGui::PushID(titulo);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(titulo);
        ImGui::SameLine();
        if (combo_animacao("##anim", p.anim, lista)) {
            p.ini = 0;
            p.fim = std::max(0, quadros_de(lista, p.anim) - 1);
        }
        const int n = std::max(1, quadros_de(lista, p.anim));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(260);
        ImGui::DragIntRange2("quadros", &p.ini, &p.fim, 0.2f, 0, n - 1, "do %d", "ao %d");
        p.ini = std::clamp(p.ini, 0, n - 1);
        p.fim = std::clamp(p.fim, p.ini, n - 1);
        ImGui::SameLine();
        ImGui::TextDisabled("(%d de %d)", p.fim - p.ini + 1, n);
        ImGui::PopID();
    };
    pedaco("1º pedaço:", p1);
    ImGui::Checkbox("Emendar com outro pedaço depois", &emendar);
    ImGui::SetItemTooltip("Por exemplo: o começo do soco e depois o fim de um chute.");
    if (emendar) pedaco("2º pedaço:", p2);
    const int total = (p1.fim - p1.ini + 1) + (emendar && !p2.anim.empty() ? p2.fim - p2.ini + 1 : 0);
    ImGui::Text("Animação nova: %d quadros", total);
    const bool pronto = !p1.anim.empty() && (!emendar || !p2.anim.empty());
    ImGui::BeginDisabled(!pronto || g_lab.load() == 1);
    if (ImGui::Button("Montar a animação")) {
        char item[256];
        if (emendar)
            std::snprintf(item, sizeof item, "%s=%s[%d-%d]+%s[%d-%d]", alvo.c_str(), p1.anim.c_str(), p1.ini, p1.fim, p2.anim.c_str(), p2.ini, p2.fim);
        else
            std::snprintf(item, sizeof item, "%s=%s[%d-%d]", alvo.c_str(), p1.anim.c_str(), p1.ini, p1.fim);
        std::vector<std::string> &leva = g_receita[cod];
        leva.erase(std::remove_if(leva.begin(), leva.end(), [&](const std::string &x) { return x.compare(0, alvo.size() + 1, alvo + "=") == 0; }),
                   leva.end());
        leva.push_back(item);
        gravar_receita(cod);
        std::string m = "Animação montada na receita.";
        // quantos quadros do comeco da animacao original ja tinham saido na montagem anterior
        const std::vector<Pedaco> antes = atual.empty() ? std::vector<Pedaco>{} : ler_pedacos(atual);
        const int saiu_antes = !antes.empty() && antes[0].anim == alvo ? antes[0].ini : 0;
        if (p1.anim == alvo) m += ajustar_acertos(l, fixo, vivo, p1.ini - saiu_antes, total);
        lab_montar();
        g_msg = m + " Montando o arquivo do " + cod + " (alguns segundos)...";
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Grava a receita e monta o arquivo com o jogo aberto. Depois volte para a seleção e escolha o personagem de novo.");
    if (!atual.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Voltar a animação original")) {
            const std::vector<Pedaco> antes = ler_pedacos(atual);
            const int saiu_antes = !antes.empty() && antes[0].anim == alvo ? antes[0].ini : 0;
            std::vector<std::string> &leva = g_receita[cod];
            leva.erase(std::remove(leva.begin(), leva.end(), atual), leva.end());
            gravar_receita(cod);
            const std::string m = ajustar_acertos(l, fixo, vivo, -saiu_antes, quadros_de(lista, alvo) * 4);
            lab_montar();
            de_quem.clear();
            g_msg = "A animação volta a ser a original." + m + " Montando o arquivo do " + cod + " (alguns segundos)...";
        }
    }
    if (g_lab.load() == 1) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.4f, 1.0f), "Montando...");
    }
    if (!g_msg.empty()) ImGui::TextWrapped("%s", g_msg.c_str());
}

// ---- estudio, aba Combo (04/12): a arvore dos combos e golpes novos
// Comando (0x54 bytes, lista da ficha +0x28 quantos / +0x2C onde): +0x08 = 0x80000000 | id<<16 | o proprio
// numero (o proximo do combo acha este por ele), +0x10 tipo (0x1 combo, 0x100 agarrao, 0x200 agarrao que
// pegou, jutsus/ultimate/itens nos bits de cima), +0x14 chao/ar (&3 == 2: no ar) e grupo, +0x18 = anterior
// (0xFF: comeca do zero) | passo<<8, +0x1C direcao (0x1000/0x2000 frente/tras no comeco, 0x4000/0x8000 no
// meio do combo, 0x0200 cima, 0x0400 baixo, 0x0100 sem direcao no meio) e tempos, +0x50 primeiro golpe.
// Golpe novo = comando e golpes copiados para o fim das listas. As listas da ficha nao tem espaco: na
// primeira vez vao para a memoria extra (0x3000000 + id * 0x10000) e o motor da a copia viva do lutador
// um espaco do tamanho novo (mods.cpp, live_room). Vale quando o personagem e escolhido de novo.
constexpr std::uint32_t kListas = 0x3000000, kListasTam = 0x10000, kGolpesEm = 0x2000;

bool encadeia(std::uint32_t c) { return (r32(c + 0x10) & 0x301) != 0; }
bool no_ar(std::uint32_t c) { return (r32(c + 0x14) & 3) == 2; }

std::vector<std::uint32_t> filhos(std::uint32_t cmds, std::uint32_t n, std::uint32_t i) {
    std::vector<std::uint32_t> v;
    for (std::uint32_t j = 0; j < n && j < 256; ++j)
        if (j != i && (r32(cmds + 0x54 * j + 0x18) & 0xFF) == i && encadeia(cmds + 0x54 * j)) v.push_back(j);
    return v;
}

bool e_raiz(std::uint32_t cmds, std::uint32_t n, std::uint32_t i) {
    const std::uint32_t c = cmds + 0x54 * i, ant = r32(c + 0x18) & 0xFF;
    return encadeia(c) && (ant >= n || ant == i || !encadeia(cmds + 0x54 * ant));
}

// "assinatura" de um comando: chao/ar, tipo e direcao, e a do anterior (para comparar dois personagens)
std::string assinatura(std::uint32_t cmds, std::uint32_t n, std::uint32_t i) {
    std::string s;
    std::uint32_t atual = i;
    for (int g = 0; g < 12; ++g) {
        const std::uint32_t c = cmds + 0x54 * atual;
        char b[48];
        std::snprintf(b, sizeof b, "%u.%X.%X/", no_ar(c) ? 1u : 0u, r32(c + 0x10) & 0x301, r32(c + 0x1C) & (kBitsDir | 0x100));
        s = b + s;
        if (e_raiz(cmds, n, atual)) break;
        atual = r32(c + 0x18) & 0xFF;
    }
    return s;
}

// as listas do personagem com espaco para crescer (na memoria extra); false se nao deu
bool listas_com_espaco(int id, std::uint32_t ficha, std::uint32_t mais_cmds, std::uint32_t mais_golpes) {
    const std::uint32_t n = r32(ficha + 0x28), cmds = r32(ficha + 0x2C), ng = r32(ficha + 0x38), golpes = r32(ficha + 0x3C);
    const std::uint32_t base = kListas + kListasTam * static_cast<std::uint32_t>(id);
    if ((n + mais_cmds) * 0x54 > kGolpesEm || (ng + mais_golpes) * 0x4C > kListasTam - kGolpesEm || n > 250 || id < 1 || id >= 128) return false;
    if (cmds == base && golpes == base + kGolpesEm) return true;  // ja estao la
    if (!na_ram(cmds) || !na_ram(golpes)) return false;
    for (std::uint32_t k = 0; k < n * 0x54; k += 4) gravar32(id, base + k, 0, r32(cmds + k));
    for (std::uint32_t k = 0; k < ng * 0x4C; k += 4) gravar32(id, base + kGolpesEm + k, 0, r32(golpes + k));
    gravar32(id, ficha + 0x2C, 0, base);
    gravar32(id, ficha + 0x3C, 0, base + kGolpesEm);
    return true;
}

struct Copia {
    std::uint32_t de;      // comando de origem (indice na lista do modelo)
    std::uint32_t anterior;  // anterior no destino (0xFF = comeca do zero)
    std::int32_t dir = -1;   // direcao nova (bits de kBitsDir|0x100), -1 = a do modelo
    std::int32_t passo = -1; // passo no combo (+0x18 bits 8..15), -1 = o do modelo
};

// fim do nome de uma animacao, sem o dono ("ANM_pkkwhol00" -> "hol00"): o papel dela no personagem
std::string papel(const std::string &nome) { return nome.size() > 8 && nome.rfind("ANM_p", 0) == 0 ? nome.substr(8) : nome; }

// Onde fica cada animacao que os golpes copiados usam. A posicao (golpe +0x00) aponta para a lista de
// nomes da ficha (+0x44 quantos, +0x48 nomes). Ordem: a mesma posicao, se o personagem tem ali uma
// animacao com o mesmo papel; outra posicao dele com o mesmo papel; senao a lista CRESCE no fim (posicao
// nova pedindo a animacao do modelo, que o Laboratorio poe no arquivo). Sem lugar: nao copia.
// (04/12: o agarrao do Kakashi usa as posicoes 131 a 134 e o Tobi so tem 115: o golpe apontava para
// fora da lista e o jogo caia. 05/12: as posicoes vazias do meio NAO servem: 70 a 77 sao as do jutsu e
// do especial (cha/chb, o jogo enche com o arquivo do jutsu escolhido) e as outras vazias o jogo usa por
// numero. Foto do teste: posicoes 71 e 74-76 do Tobi ficaram sem animacao e o agarrao travava.)
// A lista pronta das animacoes fica no objeto do lutador (+0xEE0 ate +0x1154): cabem 157, como o Kakashi.
constexpr std::uint32_t kMaxAnimacoes = 157;
struct Plano {
    std::map<std::uint32_t, std::uint32_t> pos;           // posicao no modelo -> posicao no personagem
    std::map<std::uint32_t, std::uint32_t> renomear;      // posicao no personagem -> texto do nome no modelo
    std::vector<std::string> levar;                       // animacoes que o Laboratorio poe no arquivo
    std::uint32_t total = 0;                              // quantas posicoes a lista passa a ter
};

bool planejar_animacoes(const Personagem &p, const Personagem &o, const std::vector<Copia> &lista, Plano &pl, std::string &falta) {
    const std::uint32_t nomes = r32(p.ficha + 0x48), na = r32(p.ficha + 0x44), golpes = r32(p.ficha + 0x3C), ng = r32(p.ficha + 0x38);
    const std::uint32_t onomes = r32(o.ficha + 0x48), ona = r32(o.ficha + 0x44), ogolpes = r32(o.ficha + 0x3C);
    if (!na_ram(nomes) || na > 1024 || ng > 4096) return false;
    (void)golpes;
    pl.total = na;
    for (const Copia &c : lista) {
        const auto [ini, fim] = faixa(o.ficha, c.de);
        for (std::uint32_t g = ini; g < fim; ++g) {
            const std::uint32_t pos = r32(ogolpes + 0x4C * g) & 0xFFFF;
            if (pos == 0xFFFF || pl.pos.count(pos)) continue;
            if (o.ficha == p.ficha) {
                pl.pos[pos] = pos;
                continue;
            }
            const std::string mn = pos < ona ? texto_em(r32(onomes + 4 * pos), 40) : std::string();
            if (mn.empty()) {
                if (pos < na) {
                    pl.pos[pos] = pos;
                    continue;
                }
                falta = "posição " + std::to_string(pos);
                return false;
            }
            std::int32_t achou = -1;
            if (pos < na && papel(texto_em(r32(nomes + 4 * pos), 40)) == papel(mn)) achou = static_cast<std::int32_t>(pos);
            for (std::uint32_t k = 0; k < na && achou < 0; ++k)
                if (papel(texto_em(r32(nomes + 4 * k), 40)) == papel(mn)) achou = static_cast<std::int32_t>(k);
            for (const auto &[k, t] : pl.renomear)  // ja ganhou posicao nova nesta copia
                if (achou < 0 && t == r32(onomes + 4 * pos)) achou = static_cast<std::int32_t>(k);
            if (achou < 0) {
                // posicao nova no fim: a palavra depois da lista precisa estar livre (zero)
                const std::uint32_t k = pl.total;
                if (k >= kMaxAnimacoes || r32(nomes + 4 * k) != 0) {
                    falta = mn.substr(4);
                    return false;
                }
                achou = static_cast<std::int32_t>(k);
                pl.renomear[k] = r32(onomes + 4 * pos);
                pl.total = k + 1;
                if (mn.compare(5, 3, o.cod) == 0) pl.levar.push_back(mn);
            }
            pl.pos[pos] = static_cast<std::uint32_t>(achou);
        }
    }
    return true;
}

// copia comandos (e os golpes de cada um) de 'o' para o fim das listas de 'p'. Devolve os numeros novos.
std::vector<std::uint32_t> copiar_comandos(const Personagem &p, const Personagem &o, const std::vector<Copia> &lista, std::string &aviso) {
    std::vector<std::uint32_t> novos;
    Plano pl;
    std::string falta;
    if (!planejar_animacoes(p, o, lista, pl, falta)) {
        aviso = "Não copiei: o " + p.cod + " não tem lugar para a animação " + falta +
                " (a lista de animações dele não pode crescer mais). Nada foi mudado.";
        return novos;
    }
    std::uint32_t mais_golpes = 0;
    for (const Copia &c : lista) {
        const auto [ini, fim] = faixa(o.ficha, c.de);
        mais_golpes += fim - ini;
    }
    if (!listas_com_espaco(p.id, p.ficha, static_cast<std::uint32_t>(lista.size()), mais_golpes)) {
        aviso = "Não coube: a lista de golpes deste personagem já está cheia.";
        return novos;
    }
    const std::uint32_t f = p.ficha, cmds = r32(f + 0x2C), golpes = r32(f + 0x3C), nomes = r32(f + 0x48);
    const std::uint32_t ocmds = r32(o.ficha + 0x2C), ogolpes = r32(o.ficha + 0x3C);
    std::uint32_t n = r32(f + 0x28), ng = r32(f + 0x38);
    const std::uint32_t marca = r32(cmds + 0x08) & 0xFFFF0000u;  // 0x80000000 | id << 16 do proprio personagem
    std::map<std::uint32_t, std::uint32_t> mapa;  // indice no modelo -> indice novo
    for (const Copia &c : lista) {
        const std::uint32_t src = ocmds + 0x54 * c.de, dst = cmds + 0x54 * n;
        const auto [ini, fim] = faixa(o.ficha, c.de);
        for (std::uint32_t k = 0; k < 0x54; k += 4) gravar32(p.id, dst + k, 0, r32(src + k));
        gravar32(p.id, dst + 0x08, 0, marca | n);
        const std::uint32_t ant = mapa.count(c.anterior | 0x80000000u) ? mapa[c.anterior | 0x80000000u] : c.anterior;
        std::uint32_t w18 = (r32(src + 0x18) & ~0xFFu) | (ant & 0xFF);
        if (c.passo >= 0) w18 = (w18 & ~0xFFFF00u) | (static_cast<std::uint32_t>(c.passo & 0xFF) << 8);  // folha nova: sem a marca de "continua"
        gravar32(p.id, dst + 0x18, 0, w18);
        if (c.dir >= 0) gravar32(p.id, dst + 0x1C, 0, (r32(src + 0x1C) & ~(kBitsDir | 0x100u)) | static_cast<std::uint32_t>(c.dir));
        gravar32(p.id, dst + 0x50, 0, ng);
        for (std::uint32_t g = ini; g < fim; ++g) {
            const std::uint32_t gs = ogolpes + 0x4C * g, gd = golpes + 0x4C * ng;
            for (std::uint32_t k = 0; k < 0x4C; k += 4) gravar32(p.id, gd + k, 0, r32(gs + k));
            const std::uint32_t w = r32(gs), pos = w & 0xFFFF;
            if (pos != 0xFFFF && pl.pos.count(pos)) gravar32(p.id, gd, 0, (w & 0xFFFF0000u) | pl.pos[pos]);
            ++ng;
        }
        mapa[c.de | 0x80000000u] = n;
        novos.push_back(n);
        ++n;
    }
    gravar32(p.id, f + 0x28, 0, n);
    gravar32(p.id, f + 0x38, 0, ng);
    for (const auto &[k, texto] : pl.renomear) gravar32(p.id, nomes + 4 * k, 0, texto);
    if (pl.total > r32(f + 0x44)) gravar32(p.id, f + 0x44, 0, pl.total);  // a lista cresceu
    if (!pl.levar.empty()) {
        if (!g_rec_lida) ler_receita();
        std::vector<std::string> &leva = g_receita[p.cod];
        for (const std::string &a : pl.levar)
            if (std::find(leva.begin(), leva.end(), a) == leva.end()) leva.push_back(a);
        gravar_receita(p.cod);
        lab_montar();
        aviso = "Montando as animações no arquivo do " + p.cod + " (alguns segundos)...";
    }
    return novos;
}

std::string rotulo_cmd(const Personagem &p, std::uint32_t cmds, std::uint32_t i) {
    std::string nome;
    if (p.id < 94) {
        const std::uint32_t nomes = r32(kNomes + 4u * p.id);
        if (nomes >= 0x8F3D00 && nomes <= 0x940000 && i < 128) nome = texto_em(r32(nomes + 4 * i));
    }
    std::string s = passo(cmds + 0x54 * i);
    if (s.empty()) s = tipo(cmds + 0x54 * i) == "Agarrão" ? "(pegou)" : "?";
    if (r32(cmds + 0x54 * i + 0x10) & 0x100) s = "agarrão " + s;
    if (!nome.empty()) s += "   " + nome;
    return s + "   #" + std::to_string(i);
}

// escolhe o comando no estudio (golpe ao vivo) quando o personagem esta na luta
void escolher_no_estudio(int id, std::uint32_t ficha, std::uint32_t i) {
    for (const Lutador &l : g_na_luta) {
        if (l.id != id) continue;
        const std::uint32_t vivos = r32(ficha + 0x30);
        if (!na_ram(vivos) || i >= r32(ficha + 0x28)) return;
        Ultimo &u = g_ultimo[id];
        u.obj = l.obj;
        u.comando = vivos + 0x54 * i;
        const std::uint32_t g = r32(u.comando + 0x50);
        if (na_ram(g)) u.golpe = g;
        u.acerto = 0;
        g_seguir = false;
        g_lutador_estudio = id;
        g_estudio = true;
        return;
    }
}

bool g_arvore = false;
int g_arvore_id = -1, g_modelo_id = 70;
std::int32_t g_arvore_sel = -1;

const char *kNomesDir[] = {"sem direção", "↑ cima", "↓ baixo", "→ frente", "← trás"};
std::uint32_t bits_dir(int k, bool comeco) {
    switch (k) {
    case 1: return 0x0200;
    case 2: return 0x0400;
    case 3: return comeco ? 0x1000 : 0x4000;
    case 4: return comeco ? 0x2000 : 0x8000;
    default: return comeco ? 0 : 0x0100;
    }
}

void no_da_arvore(const Personagem &p, std::uint32_t cmds, std::uint32_t n, std::uint32_t i, int fundo) {
    if (fundo > 10) return;
    const std::vector<std::uint32_t> fs = filhos(cmds, n, i);
    ImGuiTreeNodeFlags fl = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (fs.empty()) fl |= ImGuiTreeNodeFlags_Leaf;
    if (g_arvore_sel == static_cast<std::int32_t>(i)) fl |= ImGuiTreeNodeFlags_Selected;
    const bool aberto = ImGui::TreeNodeEx(reinterpret_cast<void *>(static_cast<std::uintptr_t>(i + 1)), fl, "%s", rotulo_cmd(p, cmds, i).c_str());
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
        g_arvore_sel = static_cast<std::int32_t>(i);
        escolher_no_estudio(p.id, p.ficha, i);
    }
    if (aberto) {
        for (std::uint32_t j : fs) no_da_arvore(p, cmds, n, j, fundo + 1);
        ImGui::TreePop();
    }
}

// ---- propriedades de um comando (nomes dos campos: mapa do UN5 Modding Workshop, de Matheus Silva /
// NarutimateModding; conferidos com as fichas do jogo). Comando: +0x11 agarrao (1 tentativa, 2 pegou),
// +0x18 anterior / +0x19 passo, +0x1A dificuldade do kawarimi, +0x20 chakra, +0x24 dano, +0x28 recuo,
// +0x2C efeito do dano / +0x2D efeito na defesa (bytes), +0x2E acertos / +0x30 parada no acerto /
// +0x32 velocidade do acerto (16 bits), +0x34/+0x38 alcance, +0x3C direcao do recuo, +0x40 som no ar,
// +0x42 voz, +0x44 atraso do som, +0x46 som do acerto, +0x48 particula do acerto, +0x4A som na defesa,
// +0x4C particula na defesa, +0x4E som do adversario (16 bits). +0x1C nao se mexe na copia viva.
void campo16(const char *rotulo, int id, std::uint32_t a, std::uint32_t copia, int min, int max, const char *dica) {
    const std::uint32_t w = a & ~3u, sh = (a & 2u) * 8u;
    int v = static_cast<std::int16_t>((r32(w) >> sh) & 0xFFFF);
    ImGui::SetNextItemWidth(120);
    if (ImGui::DragInt(rotulo, &v, 0.2f, min, max)) {
        const std::uint32_t nv = (r32(w) & ~(0xFFFFu << sh)) | ((static_cast<std::uint32_t>(v) & 0xFFFF) << sh);
        gravar32(id, w, copia ? (copia & ~3u) : 0, nv);
    }
    ImGui::SetItemTooltip("%s", dica);
}
void campo8(const char *rotulo, int id, std::uint32_t a, std::uint32_t copia, int min, int max, const char *dica) {
    const std::uint32_t w = a & ~3u, sh = (a & 3u) * 8u;
    int v = static_cast<int>((r32(w) >> sh) & 0xFF);
    ImGui::SetNextItemWidth(120);
    if (ImGui::DragInt(rotulo, &v, 0.1f, min, max)) {
        const std::uint32_t nv = (r32(w) & ~(0xFFu << sh)) | ((static_cast<std::uint32_t>(v) & 0xFF) << sh);
        gravar32(id, w, copia ? (copia & ~3u) : 0, nv);
    }
    ImGui::SetItemTooltip("%s", dica);
}
void campof(const char *rotulo, int id, std::uint32_t a, std::uint32_t copia, float fator, float passo, const char *dica) {
    float v = rf(a) * fator;
    ImGui::SetNextItemWidth(120);
    if (ImGui::DragFloat(rotulo, &v, passo, -100000.0f, 100000.0f, "%.2f")) gravarf(id, a, copia, v / fator);
    ImGui::SetItemTooltip("%s", dica);
}

void propriedades_do_comando(const Personagem &p, std::uint32_t cmds, std::uint32_t n, std::uint32_t i) {
    const std::uint32_t c = cmds + 0x54 * i, vivos = r32(p.ficha + 0x30);
    auto viva = [&](std::uint32_t a) { return na_copia(a, cmds, vivos); };
    // ligacao no combo: de qual golpe este continua
    const std::uint32_t ant = r32(c + 0x18) & 0xFF;
    std::string atual = ant >= n || ant == i ? std::string("começo (não continua nenhum)") : rotulo_cmd(p, cmds, ant);
    ImGui::SetNextItemWidth(320);
    if (ImGui::BeginCombo("Vem depois de", atual.c_str())) {
        if (ImGui::Selectable("começo (não continua nenhum)", ant >= n)) {
            gravar32(p.id, c + 0x18, viva(c + 0x18), (r32(c + 0x18) & ~0xFFFFu) | 0xFF);
        }
        for (std::uint32_t j = 0; j < n; ++j) {
            if (j == i || !encadeia(cmds + 0x54 * j)) continue;
            if (ImGui::Selectable(rotulo_cmd(p, cmds, j).c_str(), j == ant)) {
                const std::uint32_t passo = ((r32(cmds + 0x54 * j + 0x18) >> 8) & 0xFF) + 1;
                gravar32(p.id, c + 0x18, viva(c + 0x18), (r32(c + 0x18) & ~0xFFFFu) | (passo << 8) | j);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("O golpe anterior do combo (aperta este botão logo depois dele). \"Começo\" = sai do zero.\n"
                          "Vale na próxima luta (use Recomeçar a luta).");
    const char *agarra[] = {"não", "tentativa de agarrão", "agarrão que pegou"};
    int ag = static_cast<int>((r32(c + 0x10) >> 8) & 0xFF);
    if (ag > 2) ag = 0;
    ImGui::SetNextItemWidth(220);
    if (ImGui::Combo("Agarrão", &ag, agarra, 3)) gravar32(p.id, c + 0x10, viva(c + 0x10), (r32(c + 0x10) & ~0xFF00u) | (static_cast<std::uint32_t>(ag) << 8));
    ImGui::SetItemTooltip("Tentativa: o golpe que tenta pegar. Pegou: o que acontece quando pega (vem depois da tentativa).");
    if (ImGui::BeginTable("props", 3, ImGuiTableFlags_SizingStretchSame)) {
        ImGui::TableNextColumn();
        campof("Dano", p.id, c + 0x24, viva(c + 0x24), kFatorDano, 0.1f, "Dano (como no contador do modo treino).");
        campof("Recuo", p.id, c + 0x28, viva(c + 0x28), 1.0f, 0.01f, "Quanto o adversário é empurrado (1 = normal).");
        campof("Chakra", p.id, c + 0x20, viva(c + 0x20), 1.0f, 0.01f, "Chakra que o golpe gasta.");
        campof("Direção do recuo", p.id, c + 0x3C, viva(c + 0x3C), 1.0f, 0.01f, "Para onde o adversário voa (ângulo).");
        ImGui::TableNextColumn();
        campo16("Acertos", p.id, c + 0x2E, viva(c + 0x2E), 0, 99, "Quantas vezes o golpe acerta.");
        campo16("Parada no acerto", p.id, c + 0x30, viva(c + 0x30), 0, 99, "Quadros que a luta trava no acerto (o \"peso\" do golpe).");
        campo16("Velocidade do acerto", p.id, c + 0x32, viva(c + 0x32), -999, 999, "Velocidade do acerto (como no jogo).");
        campof("Alcance 1", p.id, c + 0x34, viva(c + 0x34), 1.0f, 1.0f, "Alcance do golpe.");
        campof("Alcance 2", p.id, c + 0x38, viva(c + 0x38), 1.0f, 1.0f, "Alcance do golpe (segundo valor).");
        ImGui::TableNextColumn();
        campo8("Efeito do dano", p.id, c + 0x2C, viva(c + 0x2C), 0, 255, "Como o adversário reage ao levar o golpe (número do efeito).");
        campo8("Efeito na defesa", p.id, c + 0x2D, viva(c + 0x2D), 0, 255, "Como o adversário reage ao defender (número do efeito).");
        campo16("Som no ar", p.id, c + 0x40, viva(c + 0x40), -1, 9999, "Som do golpe passando pelo ar (-1 = nenhum).");
        campo16("Voz", p.id, c + 0x42, viva(c + 0x42), -99, 99, "Voz do personagem no golpe.");
        campo16("Som do acerto", p.id, c + 0x46, viva(c + 0x46), -1, 9999, "Som quando acerta (-1 = nenhum).");
        campo16("Partícula do acerto", p.id, c + 0x48, viva(c + 0x48), -1, 9999, "Efeito visual quando acerta (-1 = nenhum).");
        campo16("Som na defesa", p.id, c + 0x4A, viva(c + 0x4A), -1, 9999, "Som quando o adversário defende.");
        campo16("Som do adversário", p.id, c + 0x4E, viva(c + 0x4E), -1, 9999, "Som que o adversário faz ao levar o golpe.");
        ImGui::EndTable();
    }
}

void janela_arvore(const std::vector<Personagem> &lista) {
    if (!g_arvore) return;
    ImGui::SetNextWindowPos(ImVec2(40, 60), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(560, 640), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.94f);
    if (!ImGui::Begin("Árvore de combos", &g_arvore)) {
        ImGui::End();
        return;
    }
    if (g_arvore_id < 0) g_arvore_id = g_lutador_estudio >= 0 ? g_lutador_estudio : g_sel;
    const Personagem *p = nullptr, *o = nullptr;
    for (const Personagem &x : lista) {
        if (x.id == g_arvore_id) p = &x;
        if (x.id == g_modelo_id) o = &x;
    }
    // personagem: atalhos de quem esta na luta e a lista toda
    ImGui::TextUnformatted("Personagem:");
    for (const Lutador &l : g_na_luta)
        for (const Personagem &x : lista)
            if (x.id == l.id) {
                ImGui::SameLine();
                ImGui::PushID(x.id);
                if (ImGui::SmallButton(x.cod.c_str())) {
                    g_arvore_id = x.id;
                    g_arvore_sel = -1;
                }
                ImGui::PopID();
            }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(130);
    if (ImGui::BeginCombo("##quem", p ? (std::to_string(p->id) + " " + p->cod).c_str() : "?")) {
        for (const Personagem &x : lista)
            if (ImGui::Selectable((std::to_string(x.id) + " " + x.cod).c_str(), p && x.id == p->id)) {
                g_arvore_id = x.id;
                g_arvore_sel = -1;
            }
        ImGui::EndCombo();
    }
    if (!p) {
        ImGui::End();
        return;
    }
    const std::uint32_t cmds = r32(p->ficha + 0x2C), n = r32(p->ficha + 0x28);
    if (!na_ram(cmds) || n == 0 || n > 256) {
        ImGui::TextDisabled("Não achei a lista de comandos deste personagem.");
        ImGui::End();
        return;
    }
    // ficha +0x18: o objeto que segura o adversario no agarrao (o "dummy" do modelo de agarrao, 2???hol0;
    // mapa do UN5 Modding Workshop). O Tobi da custom aponta para um que o arquivo dele nao tem.
    {
        const std::string segura = texto_em(r32(p->ficha + 0x18), 48);
        ImGui::SetNextItemWidth(260);
        if (ImGui::BeginCombo("Segura no agarrão", segura.empty() ? "(nada)" : segura.c_str())) {
            for (const Osso &o : kOssos) {
                if (!*o.nome || texto_em(o.texto, 48) != o.nome) continue;
                if (ImGui::Selectable(o.pt, segura == o.nome)) gravar32(p->id, p->ficha + 0x18, 0, o.texto);
            }
            for (const Personagem &x : lista) {  // o objeto de agarrao de outro personagem
                const std::string d = texto_em(r32(x.ficha + 0x18), 48);
                if (x.id == p->id || d.find("hol") == std::string::npos) continue;
                if (ImGui::Selectable((d + "  (do " + x.cod + ")").c_str(), segura == d)) gravar32(p->id, p->ficha + 0x18, 0, r32(x.ficha + 0x18));
            }
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("Onde o adversário fica preso quando o agarrão pega. O normal é o objeto de agarrão do próprio\n"
                              "personagem (OBJ_eff_dummy_xxxhol0), que precisa existir no arquivo dele. Vale na próxima luta.");
    }
    ImGui::TextDisabled("Clique num golpe para abrir no estúdio (com o personagem na luta).");
    ImGui::SameLine();
    if (ImGui::SmallButton("Recomeçar a luta")) g_msg = reiniciar_luta();
    ImGui::SetItemTooltip("Modo treino: recomeça a luta com os mesmos personagens, que são carregados de novo\n(golpes novos e animações montadas passam a valer).");
    // a arvore: chao, ar, agarroes e o resto
    if (ImGui::BeginChild("arvore", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() * 6.5f), ImGuiChildFlags_Borders)) {
        const char *grupos[] = {"No chão", "No ar", "Agarrões"};
        for (int gq = 0; gq < 3; ++gq) {
            if (!ImGui::CollapsingHeader(grupos[gq], ImGuiTreeNodeFlags_DefaultOpen)) continue;
            for (std::uint32_t i = 0; i < n; ++i) {
                const std::uint32_t c = cmds + 0x54 * i;
                if (!e_raiz(cmds, n, i)) continue;
                const int g = (r32(c + 0x10) & 0x300) ? 2 : (no_ar(c) ? 1 : 0);
                if (g == gq) no_da_arvore(*p, cmds, n, i, 0);
            }
        }
        if (ImGui::CollapsingHeader("Jutsus, ultimate e itens")) {
            for (std::uint32_t i = 0; i < n; ++i) {
                const std::uint32_t c = cmds + 0x54 * i;
                if (encadeia(c)) continue;
                ImGui::BulletText("%s  (%s)", rotulo_cmd(*p, cmds, i).c_str(), tipo(c).c_str());
            }
        }
    }
    ImGui::EndChild();
    // golpe novo depois do escolhido
    static int dir = 0;
    if (g_arvore_sel >= 0 && static_cast<std::uint32_t>(g_arvore_sel) < n) {
        const std::uint32_t sel = static_cast<std::uint32_t>(g_arvore_sel), c = cmds + 0x54 * sel;
        ImGui::Text("Escolhido: %s", rotulo_cmd(*p, cmds, sel).c_str());
        if (ImGui::TreeNode("Propriedades deste golpe")) {
            propriedades_do_comando(*p, cmds, n, sel);
            ImGui::TreePop();
        }
        if (encadeia(c)) {
            ImGui::SetNextItemWidth(150);
            ImGui::Combo("##dir", &dir, kNomesDir, 5);
            const std::uint32_t nova = bits_dir(dir, false);
            bool ocupado = false;
            for (std::uint32_t j : filhos(cmds, n, sel)) ocupado = ocupado || (r32(cmds + 0x54 * j + 0x1C) & (kBitsDir | 0x100)) == nova;
            ImGui::SameLine();
            ImGui::BeginDisabled(ocupado);
            if (ImGui::Button("+ Golpe novo depois deste")) {
                std::string aviso;
                // modelo: um golpe que ja vem depois deste (mesmo jeito de golpe final); sem nenhum, este mesmo
                const std::vector<std::uint32_t> irmaos = filhos(cmds, n, sel);
                Copia cp{irmaos.empty() ? sel : irmaos.front(), sel, static_cast<std::int32_t>(nova)};
                if (irmaos.empty()) cp.passo = static_cast<std::int32_t>(((r32(c + 0x18) >> 8) & 0xFF) + 1);
                const auto novos = copiar_comandos(*p, *p, {cp}, aviso);
                if (!novos.empty()) {
                    g_arvore_sel = static_cast<std::int32_t>(novos[0]);
                    salvar(*p);
                    g_msg = "Golpe novo #" + std::to_string(novos[0]) + " (cópia deste). Volte para a seleção e escolha o " + p->cod +
                            " de novo para ele valer; depois mude a animação e o acerto no estúdio." + (aviso.empty() ? "" : " " + aviso);
                } else {
                    g_msg = aviso;
                }
            }
            ImGui::EndDisabled();
            ImGui::SetItemTooltip(ocupado ? "Já tem um golpe nessa direção depois deste." : "Cria um golpe novo depois deste no combo, copiado de um que já vem depois dele\n(ou deste mesmo). Depois troque a animação e o acerto no estúdio.");
        }
    }
    // o que o modelo tem e este nao
    ImGui::SeparatorText("Comparar com outro personagem");
    ImGui::SetNextItemWidth(130);
    if (ImGui::BeginCombo("Modelo", o ? (std::to_string(o->id) + " " + o->cod).c_str() : "?")) {
        for (const Personagem &x : lista)
            if (x.id != p->id && ImGui::Selectable((std::to_string(x.id) + " " + x.cod).c_str(), o && x.id == o->id)) g_modelo_id = x.id;
        ImGui::EndCombo();
    }
    if (o && o->id != p->id) {
        const std::uint32_t ocmds = r32(o->ficha + 0x2C), on = r32(o->ficha + 0x28);
        std::map<std::string, std::uint32_t> tem;
        for (std::uint32_t i = 0; i < n; ++i)
            if (encadeia(cmds + 0x54 * i)) tem[assinatura(cmds, n, i)] = i;
        int faltam = 0;
        const bool lista_ok = na_ram(ocmds) && on <= 256;
        if (lista_ok && ImGui::BeginChild("falta", ImVec2(0, ImGui::GetFrameHeightWithSpacing() * 3.2f))) {
            for (std::uint32_t i = 0; i < on; ++i) {
                const std::uint32_t c = ocmds + 0x54 * i;
                if (!encadeia(c) || tem.count(assinatura(ocmds, on, i))) continue;
                // so o primeiro que falta de cada ramo (o resto vem junto)
                const std::uint32_t ant = r32(c + 0x18) & 0xFF;
                const bool raiz = e_raiz(ocmds, on, i);
                if (!raiz && !tem.count(assinatura(ocmds, on, ant))) continue;
                ++faltam;
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::SmallButton("Trazer")) {
                    std::vector<Copia> v;
                    const std::uint32_t pai = raiz ? 0xFF : tem[assinatura(ocmds, on, ant)];
                    for (std::uint32_t k : sequencia(ocmds, on, i)) v.push_back({k, k == i ? pai : ((r32(ocmds + 0x54 * k + 0x18) & 0xFF) | 0x80000000u), -1});
                    std::string aviso;
                    const auto novos = copiar_comandos(*p, *o, v, aviso);
                    if (!novos.empty()) {
                        salvar(*p);
                        g_msg = std::to_string(novos.size()) + " golpe(s) trazido(s) do " + o->cod + ". Volte para a seleção e escolha o " + p->cod +
                                " de novo." + (aviso.empty() ? "" : " " + aviso);
                    } else {
                        g_msg = aviso;
                    }
                }
                ImGui::SetItemTooltip("Copia este golpe (e os que vêm depois dele no combo) para o %s.", p->cod.c_str());
                ImGui::SameLine();
                bool ar = false;
                ImGui::Text("%s%s  (%zu golpe(s))", no_ar(c) ? "no ar: " : "", botoes(ocmds, on, i, ar).c_str(), sequencia(ocmds, on, i).size());
                ImGui::PopID();
            }
            if (!faltam) ImGui::TextDisabled("O %s tem todos os combos e agarrões do %s.", p->cod.c_str(), o->cod.c_str());
        }
        if (lista_ok) ImGui::EndChild();
    }
    if (!g_msg.empty()) ImGui::TextWrapped("%s", g_msg.c_str());
    ImGui::End();
}

// ---- janela do estudio: um golpe por vez, com controle de tempo, medidor e as propriedades
void escolha_osso(int id, std::uint32_t campo, std::uint32_t copia) {
    const std::string agora = texto_em(r32(copia ? copia : campo), 48);
    ImGui::SetNextItemWidth(220);
    if (ImGui::BeginCombo("Parte do corpo", osso_pt(agora).c_str())) {
        for (const Osso &o : kOssos) {
            if (texto_em(o.texto, 48) != o.nome) continue;  // executavel diferente: nao oferece
            if (ImGui::Selectable(o.pt, agora == o.nome)) gravar32(id, campo, copia, o.texto);
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Onde a bola fica presa. Também dá para arrastar a bola na tela até uma junta.");
}

void controles_de_tempo() {
    if (ImGui::Button("Recomeçar a luta")) g_msg = reiniciar_luta();
    ImGui::SetItemTooltip("Modo treino: recomeça a luta com os mesmos personagens, que são carregados de novo\n"
                          "(golpes novos e animações montadas passam a valer, sem voltar para a seleção).");
    ImGui::SameLine();
    if (ImGui::Button(ps2::pausado() ? "  Continuar (F3)  " : "  Pausar (F3)  ")) ps2::pausar(!ps2::pausado());
    ImGui::SameLine();
    ImGui::BeginDisabled(!ps2::pausado());
    if (ImGui::Button("Andar 1 quadro (F4)")) ps2::avancar_quadro();
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Com a luta pausada, anda um quadro do jogo. Segurar F4 anda sem parar.");
    ImGui::SameLine();
    ImGui::TextUnformatted("  Velocidade da luta:");
    for (int k : {1, 2, 4}) {
        ImGui::SameLine();
        char r[16];
        std::snprintf(r, sizeof r, k == 1 ? "normal" : "1/%d", k);
        if (ImGui::RadioButton(r, ps2::lento() == k)) ps2::definir_lento(k);
    }
    ImGui::SetItemTooltip("Câmera lenta para ver o golpe acontecendo (o som fica picotado).");
}

void janela_estudio(float W, float H) {
    if (!g_estudio) return;
    ImGui::SetNextWindowPos(ImVec2(W * 0.5f, H - 12), ImGuiCond_FirstUseEver, ImVec2(0.5f, 1.0f));
    ImGui::SetNextWindowSize(ImVec2(std::min(W - 40, 1300.0f), 0), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.94f);
    if (!ImGui::Begin("Estúdio de golpes", &g_estudio)) {
        ImGui::End();
        return;
    }
    // 1. quem e o tempo
    bool achou = false;
    for (const Lutador &l : g_na_luta) achou = achou || l.id == g_lutador_estudio;
    if (!achou && !g_na_luta.empty()) g_lutador_estudio = g_na_luta.front().id;
    ImGui::TextUnformatted("Lutador:");
    for (const Lutador &l : g_na_luta) {
        const std::string arq = texto_em(r32(l.ficha + 0x08), 24);
        if (arq.size() < 4) continue;
        ImGui::SameLine();
        ImGui::PushID(static_cast<int>(l.obj));
        const bool este = l.id == g_lutador_estudio;
        if (este) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.5f, 0.25f, 1.0f));
        if (ImGui::SmallButton(arq.substr(1, 3).c_str())) g_lutador_estudio = l.id;
        if (este) ImGui::PopStyleColor();
        ImGui::PopID();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Árvore de combos")) {
        g_arvore = !g_arvore;
        g_arvore_id = g_lutador_estudio;
    }
    ImGui::SetItemTooltip("Todos os combos do personagem em árvore: clique num golpe para abrir aqui, crie golpes novos\n"
                          "ou traga os que outro personagem tem e este não.");
    controles_de_tempo();
    bool b = g_bolas.load();
    if (ImGui::Checkbox("Bola de acerto (F2)", &b)) g_bolas = b;
    ImGui::SetItemTooltip("Mostra a bola também com o painel fechado.");
    ImGui::SameLine();
    ImGui::Checkbox("Esqueleto", &g_esqueleto);
    ImGui::SetItemTooltip("Pontos nas juntas: dá para clicar numa junta para prender a bola nela.");
    ImGui::SameLine();
    ImGui::Checkbox("Conferir com a do jogo", &g_bola_jogo);
    ImGui::SetItemTooltip("Desenha em azul claro a bola que o próprio jogo calculou no quadro do acerto.");
    ImGui::SameLine();
    ImGui::Checkbox("Seguir o último golpe", &g_seguir);
    if (!g_na_luta.empty() && !no_treino()) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1.0f), "(fora do modo treino: Recomeçar a luta não funciona)");
    }
    ImGui::SetItemTooltip("Ligado: o estúdio pula para cada golpe que o lutador faz.\nDesligado: fica no golpe escolhido, mesmo fazendo outros.");
    ImGui::Separator();

    const auto it = g_ultimo.find(g_lutador_estudio);
    Lutador l;
    if (g_na_luta.empty()) {
        ImGui::TextWrapped("Entre numa luta (de preferência no modo treino). O estúdio mostra cada golpe que o lutador fizer.");
        ImGui::End();
        return;
    }
    if (it == g_ultimo.end() || !lutador_valido(it->second.obj, l) || !it->second.golpe) {
        ImGui::TextWrapped("Feche o painel (F1), faça um golpe na luta e abra de novo: ele aparece aqui.");
        ImGui::End();
        return;
    }
    Ultimo &u = it->second;
    // 2. qual golpe: nome do comando e os pedacos dele (um comando pode ter varios golpes em sequencia)
    const std::uint32_t cmds = r32(l.ficha + 0x30), nc = r32(l.ficha + 0x28);
    int ci = -1;
    if (na_ram(cmds) && u.comando >= cmds && (u.comando - cmds) % 0x54 == 0 && (u.comando - cmds) / 0x54 < nc) ci = static_cast<int>((u.comando - cmds) / 0x54);
    std::string nome;
    if (ci >= 0 && l.id < 94) {
        const std::uint32_t nomes = r32(kNomes + 4u * l.id);
        if (nomes >= 0x8F3D00 && nomes <= 0x940000) nome = texto_em(r32(nomes + 4u * ci));
    }
    if (nome.empty()) nome = ci >= 0 ? "Comando " + std::to_string(ci) : "Golpe";
    const std::vector<std::uint32_t> seq = golpes_do_comando(u.comando);
    int pos = -1;
    for (std::size_t i = 0; i < seq.size(); ++i)
        if (seq[i] == u.golpe) pos = static_cast<int>(i);
    std::string anim;
    quadros_do_golpe(l, u.golpe, &anim);
    ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.4f, 1.0f), "%s", nome.c_str());
    if (seq.size() > 1 && pos >= 0) {
        ImGui::SameLine(0, 20);
        ImGui::BeginDisabled(pos == 0);
        if (ImGui::ArrowButton("antes", ImGuiDir_Left)) { u.golpe = seq[pos - 1]; u.acerto = 0; g_seguir = false; }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::Text("parte %d de %zu", pos + 1, seq.size());
        ImGui::SameLine();
        ImGui::BeginDisabled(pos + 1 >= static_cast<int>(seq.size()));
        if (ImGui::ArrowButton("depois", ImGuiDir_Right)) { u.golpe = seq[pos + 1]; u.acerto = 0; g_seguir = false; }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("Este comando tem %zu partes em sequência (cada uma com a sua animação e o seu acerto).", seq.size());
    }
    ImGui::SameLine(0, 20);
    ImGui::TextDisabled("golpe #%d  ·  %s", indice_do_golpe(l, u.golpe), anim.c_str());

    // 3. medidor grande: arraste para escolher os quadros que machucam
    const int gi = indice_do_golpe(l, u.golpe);
    if (gi < 0) {
        ImGui::TextDisabled("Não achei este golpe na lista do personagem.");
        ImGui::End();
        return;
    }
    const std::uint32_t fixo = r32(l.ficha + 0x3C) + 0x4C * static_cast<std::uint32_t>(gi);
    const std::uint32_t vivo = u.golpe != fixo ? u.golpe : 0;
    Acerto blocos[2];
    bool tem[2] = {ler_acerto(u.golpe + 0x1C, blocos[0]), ler_acerto(u.golpe + 0x34, blocos[1])};
    if (!tem[u.acerto]) u.acerto = tem[0] ? 0 : (tem[1] ? 1 : 0);
    const Faixas f = faixas_do_golpe(l, u.golpe);
    GolpeAgora g;
    const int agora = golpe_agora(l, g) && g.golpe == u.golpe ? g.quadro : -1;
    const float largura = ImGui::GetContentRegionAvail().x;
    const float cel = std::clamp(largura / static_cast<float>(f.n), 6.0f, 30.0f), alto = 34.0f;
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("medidor", ImVec2(cel * f.n, alto + ImGui::GetTextLineHeight() + 4));
    desenhar_medidor(ImGui::GetWindowDrawList(), p0, cel, alto, f, agora, true);
    static int ancora = -1;
    const int sob = std::clamp(static_cast<int>((ImGui::GetIO().MousePos.x - p0.x) / cel), 0, f.n - 1);
    const std::uint32_t off = u.acerto ? 0x34u : 0x1Cu;
    if (tem[u.acerto]) {
        if (ImGui::IsItemActivated()) ancora = sob;
        if (ImGui::IsItemActive() && ancora >= 0) {
            const std::uint32_t novo = static_cast<std::uint32_t>(std::min(ancora, sob)) | (static_cast<std::uint32_t>(std::max(ancora, sob)) << 16);
            if (novo != r32(u.golpe + off + 4)) gravar32(l.id, fixo + off + 4, vivo ? vivo + off + 4 : 0, novo);
        }
    }
    if (ImGui::IsItemDeactivated()) ancora = -1;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Quadro %d\nArraste para escolher os quadros em que o golpe machuca.\nVerde = início · Vermelho = machuca · Azul = recuperação", sob);
    // legenda
    auto quadradinho = [](ImU32 cor, const char *t) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float s = ImGui::GetTextLineHeight() - 4;
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x, p.y + 2), ImVec2(p.x + s, p.y + 2 + s), cor, 2.0f);
        ImGui::Dummy(ImVec2(s, s));
        ImGui::SameLine();
        ImGui::TextUnformatted(t);
        ImGui::SameLine(0, 16);
    };
    quadradinho(kVerde, "início");
    quadradinho(kVermelho, "machuca");
    if (tem[1]) quadradinho(kLaranja, "machuca (2º acerto)");
    quadradinho(kAzul, "recuperação");
    ImGui::NewLine();
    ImGui::TextUnformatted(resumo_faixas(f).c_str());

    // 4. propriedades do acerto escolhido
    if (!tem[0] && !tem[1]) {
        ImGui::TextDisabled("Esta parte do golpe não tem acerto. Use as setas acima para ir até a parte que machuca.");
    } else {
        if (tem[0] && tem[1]) {
            ImGui::RadioButton("1º acerto", &u.acerto, 0);
            ImGui::SameLine();
            ImGui::RadioButton("2º acerto", &u.acerto, 1);
            ImGui::SameLine(0, 20);
        }
        const Acerto &a = blocos[u.acerto];
        float raio = a.raio;
        ImGui::SetNextItemWidth(140);
        if (ImGui::SliderFloat("Tamanho da bola", &raio, 5.0f, 300.0f, "%.0f")) gravarf(l.id, fixo + off + 8, vivo ? vivo + off + 8 : 0, std::round(raio));
        ImGui::SetItemTooltip("Também dá para arrastar a borda da bola na tela.");
        ImGui::SameLine(0, 20);
        escolha_osso(l.id, fixo + off + 0xC, vivo ? vivo + off + 0xC : 0);
        float frente = a.frente, alto = a.alto;
        ImGui::SetNextItemWidth(110);
        if (ImGui::DragFloat("Para a frente", &frente, 1.0f, -1000.0f, 1000.0f, "%.0f")) gravarf(l.id, fixo + off + 0x10, vivo ? vivo + off + 0x10 : 0, std::round(frente));
        ImGui::SetItemTooltip("Quanto a bola sai do osso para a frente do personagem (negativo = para trás).\nTambém dá para arrastar a bola na tela.");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110);
        if (ImGui::DragFloat("Para cima", &alto, 1.0f, -1000.0f, 1000.0f, "%.0f")) gravarf(l.id, fixo + off + 0x14, vivo ? vivo + off + 0x14 : 0, std::round(alto));
        ImGui::SetItemTooltip("Quanto a bola sai do osso para cima (negativo = para baixo).");
        const std::uint32_t q = r32(vivo ? vivo + 4 : fixo + 4);
        float vel = static_cast<float>(q >> 16) / 256.0f;
        ImGui::SetNextItemWidth(140);
        if (ImGui::SliderFloat("Velocidade do movimento", &vel, 0.25f, 3.0f, "%.2fx")) {
            const std::uint32_t v = static_cast<std::uint32_t>(std::clamp(vel, 0.1f, 4.0f) * 256.0f + 0.5f);
            gravar32(l.id, fixo + 4, vivo ? vivo + 4 : 0, (r32(fixo + 4) & 0xFFFFu) | (v << 16));
        }
        ImGui::SetItemTooltip("1.00x = normal. A faixa de quadros encolhe ou estica junto; confira de novo onde ele machuca.");
    }
    const std::string arq = texto_em(r32(l.ficha + 0x08), 24);
    const Personagem p{l.id, l.ficha, arq.size() >= 4 ? arq.substr(1, 3) : std::string("???")};
    if (ImGui::CollapsingHeader("Cortar e emendar a animação deste golpe")) secao_animacao(l, p.cod, u.golpe, fixo, vivo);
    ImGui::Separator();
    if (ImGui::Button("Salvar")) salvar(p);
    ImGui::SetItemTooltip("Guarda as mudanças para as próximas sessões (mods\\golpes-%s.patch).", p.cod.c_str());
    ImGui::SameLine();
    if (ImGui::Button("Desfazer")) desfazer(l.id);
    ImGui::SetItemTooltip("Volta tudo deste personagem ao que era ao abrir o jogo.");
    ImGui::SameLine(0, 20);
    ImGui::Checkbox("Mostrar a lista de golpes", &g_lista);
    ImGui::SetItemTooltip("A janela grande de cima (dano, avanço, alcance, trocar golpe). Desligue para ver mais da luta.");
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("Dica: pause (F3) e mexa direto na tela: arraste a borda da bola para mudar o tamanho; arraste a bola para mudar o lugar "
                       "(solte em cima de uma junta, ponto branco, para prendê-la nessa parte do corpo). Golpe novo ou animação montada: "
                       "\"Recomeçar a luta\" carrega o personagem de novo.");
    ImGui::PopStyleColor();
    ImGui::End();
}

// ---- despertar (buff): cor da aura e bonus. Mapa do UN5 Modding Workshop (Matheus Silva /
// NarutimateModding), conferido nas fotos: 0x5C91B0 + 8*id = qual despertar o personagem usa (com
// +4 = quantos; mais de um: a palavra e um ponteiro para a lista de numeros de 16 bits);
// 0x5A8260 + 0x64*n = o despertar: +0x0C duracao, +0x14 dano, +0x18 defesa, +0x1C velocidade,
// +0x20 pulo, +0x5C cor do corpo (ponteiro para 0x5A8150 + 0x10*k, 0 = nenhuma), +0x60 aura.
constexpr std::uint32_t kDespertares = 0x5A8260, kDespertarDe = 0x5C91B0, kCoresCorpo = 0x5A8150;
const char *kAuras[] = {"branca", "azul escura", "vermelha", "verde", "rosa", "nenhuma", "azul clara", "branca 2", "amarela",
                        "amarela 2", "preta", "insetos", "folhas", "bolhas", "areia", "nenhuma 2", "pétalas (precisa de modelo)"};
const char *kCoresDoCorpo[] = {"nenhuma", "amarelo", "amarelo 2", "vermelho", "branco", "azul escuro", "azul claro", "azul escuro 2", "roxo",
                               "preto", "branco 2", "branco 3", "branco 4", "branco 5", "preto 5", "preto 6", "preto 7", "preto 8"};

std::vector<std::uint32_t> despertares_de(int id) {
    std::vector<std::uint32_t> v;
    const std::uint32_t w = r32(kDespertarDe + 8u * id), n = r32(kDespertarDe + 8u * id + 4);
    if (n > 1 && n < 16 && na_ram(w)) {
        for (std::uint32_t j = 0; j < n; ++j) v.push_back((r32((w + 2 * j) & ~3u) >> (((w + 2 * j) & 2) * 8)) & 0xFFFF);
    } else if (w < 512) {
        v.push_back(w);
    }
    return v;
}

void secao_despertar(const Personagem &p, const std::vector<Personagem> &lista) {
    if (!ImGui::CollapsingHeader("Despertar: cor da aura e bônus")) return;
    for (std::uint32_t k : despertares_de(p.id)) {
        const std::uint32_t b = kDespertares + 0x64 * k;
        if (!na_ram(b + 0x64)) continue;
        ImGui::PushID(static_cast<int>(k));
        std::string outros;
        for (const Personagem &x : lista)
            if (x.id != p.id)
                for (std::uint32_t k2 : despertares_de(x.id))
                    if (k2 == k) outros += (outros.empty() ? "" : ", ") + x.cod;
        ImGui::SeparatorText(("Despertar " + std::to_string(k)).c_str());
        if (!outros.empty()) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1.0f), "(também usado por: %s)", outros.c_str());
        }
        int aura = static_cast<int>(r32(b + 0x60));
        ImGui::SetNextItemWidth(200);
        if (aura >= 0 && aura < 17 && ImGui::Combo("Aura", &aura, kAuras, 17)) gravar32(p.id, b + 0x60, 0, static_cast<std::uint32_t>(aura));
        ImGui::SetItemTooltip("A aura em volta do personagem quando ele desperta.");
        ImGui::SameLine();
        const std::uint32_t cor = r32(b + 0x5C);
        int ci = cor >= kCoresCorpo && cor < kCoresCorpo + 0x110 && (cor - kCoresCorpo) % 0x10 == 0 ? static_cast<int>((cor - kCoresCorpo) / 0x10) + 1 : 0;
        ImGui::SetNextItemWidth(160);
        if (ImGui::Combo("Cor do corpo", &ci, kCoresDoCorpo, 18)) gravar32(p.id, b + 0x5C, 0, ci == 0 ? 0u : kCoresCorpo + 0x10u * static_cast<std::uint32_t>(ci - 1));
        ImGui::SetItemTooltip("O brilho na cor do personagem durante o despertar.");
        if (ImGui::BeginTable("bonus", 3, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextColumn();
            campof("Dano", p.id, b + 0x14, 0, 1.0f, 0.01f, "Multiplica o dano (1 = normal).");
            campof("Defesa", p.id, b + 0x18, 0, 1.0f, 0.01f, "Multiplica a defesa (1 = normal).");
            ImGui::TableNextColumn();
            campof("Velocidade", p.id, b + 0x1C, 0, 1.0f, 0.01f, "Multiplica a velocidade (1 = normal).");
            campof("Pulo", p.id, b + 0x20, 0, 1.0f, 0.01f, "Multiplica a altura do pulo (1 = normal).");
            ImGui::TableNextColumn();
            int dur = static_cast<int>(r32(b + 0xC));
            ImGui::SetNextItemWidth(120);
            if (dur >= 0 && ImGui::DragInt("Duração", &dur, 1.0f, 1, 9999)) gravar32(p.id, b + 0xC, 0, static_cast<std::uint32_t>(dur));
            ImGui::SetItemTooltip(dur < 0 ? "Sem fim." : "Quanto tempo dura (quadros).");
            ImGui::EndTable();
        }
        ImGui::PopID();
    }
    ImGui::TextDisabled("Vale na próxima vez que ele despertar. \"Salvar\" guarda para as próximas sessões.");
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
    if (g_escolher_lutador.exchange(false) && !g_na_luta.empty()) {
        bool esta = false;
        for (const Lutador &l : g_na_luta) esta = esta || l.id == g_sel;
        if (!esta) g_sel = g_na_luta.front().id;
        g_lutador_estudio = g_sel;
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
    secao_despertar(*p, lista);
    ImGui::Checkbox("Estúdio de golpes", &g_estudio);
    ImGui::SameLine();
    if (ImGui::Checkbox("Árvore de combos", &g_arvore)) g_arvore_id = g_sel;
    ImGui::SetItemTooltip("Janela embaixo da tela com o golpe que o lutador acabou de fazer: quadros em que machuca,\n"
                          "tamanho da bola, parte do corpo, velocidade, pausa e câmera lenta.");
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
        if (g_aberto.load()) {
            lab_acompanhar();  // montagem do laboratorio terminou: o motor rele a pasta (tambem sem a lista)
            if (g_lista || !g_estudio) ui();
            janela_estudio(w, h);
            static std::vector<Personagem> todos;
            static int quando = 0;
            if (g_arvore && (todos.empty() || ++quando % 120 == 0)) todos = listar();
            janela_arvore(todos);
        }
        const bool estudio = g_aberto.load() && g_estudio;
        if (bolas || estudio) desenhar_bolas(lut, w, h, bolas, estudio);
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
