#include "json.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "platform.hpp"

namespace nnl {

static const Json nullJson;

bool Json::asBool(const char* what) const {
    require(type_ == Type::Bool, what);
    return bool_;
}
double Json::asNumber(const char* what) const {
    require(type_ == Type::Number, what);
    return number_;
}
const std::string& Json::asString(const char* what) const {
    require(type_ == Type::String, what);
    return string_;
}
const std::vector<Json>& Json::asArray(const char* what) const {
    require(type_ == Type::Array, what);
    return array_;
}
const std::map<std::string, Json>& Json::asObject(const char* what) const {
    require(type_ == Type::Object, what);
    return object_;
}
const Json& Json::operator[](const std::string& key) const {
    if (type_ != Type::Object) return nullJson;
    auto it = object_.find(key);
    return it == object_.end() ? nullJson : it->second;
}
Json& Json::set(const std::string& key, Json value) {
    type_ = Type::Object;
    return object_[key] = std::move(value);
}
Json& Json::push(Json value) {
    type_ = Type::Array;
    array_.push_back(std::move(value));
    return array_.back();
}

namespace {
struct Parser {
    const std::string& s;
    size_t i = 0;
    int depth = 0;
    [[noreturn]] void fail() { throw LauncherError("Catálogo de versões inválido."); }
    void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i; }
    bool eat(char c) { ws(); if (i < s.size() && s[i] == c) { ++i; return true; } return false; }
    void expect(char c) { if (!eat(c)) fail(); }
    bool literal(const char* word) {
        size_t n = std::char_traits<char>::length(word);
        if (s.compare(i, n, word) == 0) { i += n; return true; }
        return false;
    }
    static void utf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) out += char(cp);
        else if (cp < 0x800) { out += char(0xC0 | cp >> 6); out += char(0x80 | (cp & 63)); }
        else if (cp < 0x10000) { out += char(0xE0 | cp >> 12); out += char(0x80 | (cp >> 6 & 63)); out += char(0x80 | (cp & 63)); }
        else { out += char(0xF0 | cp >> 18); out += char(0x80 | (cp >> 12 & 63)); out += char(0x80 | (cp >> 6 & 63)); out += char(0x80 | (cp & 63)); }
    }
    uint32_t hex4() {
        if (i + 4 > s.size()) fail();
        uint32_t v = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= uint32_t(c - '0');
            else if (c >= 'a' && c <= 'f') v |= uint32_t(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= uint32_t(c - 'A' + 10);
            else fail();
        }
        return v;
    }
    std::string string() {
        expect('"');
        std::string out;
        while (true) {
            if (i >= s.size()) fail();
            unsigned char c = static_cast<unsigned char>(s[i++]);
            if (c == '"') return out;
            if (c < 0x20) fail();
            if (c != '\\') { out += char(c); continue; }
            if (i >= s.size()) fail();
            char e = s[i++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp = hex4();
                    if (cp >= 0xD800 && cp < 0xDC00) {
                        if (!literal("\\u")) fail();
                        uint32_t lo = hex4();
                        if (lo < 0xDC00 || lo > 0xDFFF) fail();
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) fail();
                    utf8(out, cp);
                    break;
                }
                default: fail();
            }
        }
    }
    Json value() {
        if (++depth > 64) fail();
        ws();
        if (i >= s.size()) fail();
        Json result;
        char c = s[i];
        if (c == '{') {
            ++i;
            result = Json::object();
            if (!eat('}')) {
                do {
                    ws();
                    std::string key = string();
                    expect(':');
                    if (!result[key].isNull()) fail();  // duplicate keys are ambiguous
                    result.set(key, value());
                } while (eat(','));
                expect('}');
            }
        } else if (c == '[') {
            ++i;
            result = Json::array();
            if (!eat(']')) {
                do result.push(value()); while (eat(','));
                expect(']');
            }
        } else if (c == '"') {
            result = Json(string());
        } else if (literal("true")) {
            result = Json(true);
        } else if (literal("false")) {
            result = Json(false);
        } else if (literal("null")) {
            result = Json();
        } else {
            size_t start = i;
            if (s[i] == '-') ++i;
            while (i < s.size() && (isdigit(static_cast<unsigned char>(s[i])) || s[i] == '.' || s[i] == 'e' ||
                                    s[i] == 'E' || s[i] == '+' || s[i] == '-'))
                ++i;
            std::string number = s.substr(start, i - start);
            char* end = nullptr;
            double v = std::strtod(number.c_str(), &end);
            if (number.empty() || *end || !std::isfinite(v)) fail();
            result = Json(v);
        }
        --depth;
        return result;
    }
};

void escape(std::string& out, const std::string& text) {
    out += '"';
    for (unsigned char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); out += b; }
                else out += char(c);
        }
    }
    out += '"';
}

void write(std::string& out, const Json& j, int indent) {
    std::string pad(size_t(indent + 2), ' '), close(size_t(indent), ' ');
    switch (j.type()) {
        case Json::Type::Null: out += "null"; break;
        case Json::Type::Bool: out += j.asBool("") ? "true" : "false"; break;
        case Json::Type::Number: {
            double v = j.asNumber("");
            char b[32];
            if (v == std::floor(v) && std::fabs(v) < 9.007199254740992e15) std::snprintf(b, sizeof b, "%.0f", v);
            else std::snprintf(b, sizeof b, "%.17g", v);
            out += b;
            break;
        }
        case Json::Type::String: escape(out, j.asString("")); break;
        case Json::Type::Array: {
            const auto& a = j.asArray("");
            if (a.empty()) { out += "[]"; break; }
            out += "[\n";
            for (size_t k = 0; k < a.size(); ++k) {
                out += pad;
                write(out, a[k], indent + 2);
                out += k + 1 < a.size() ? ",\n" : "\n";
            }
            out += close + "]";
            break;
        }
        case Json::Type::Object: {
            const auto& o = j.asObject("");
            if (o.empty()) { out += "{}"; break; }
            out += "{\n";
            size_t k = 0;
            for (const auto& [key, value] : o) {  // std::map keeps keys sorted
                out += pad;
                escape(out, key);
                out += " : ";
                write(out, value, indent + 2);
                out += ++k < o.size() ? ",\n" : "\n";
            }
            out += close + "}";
            break;
        }
    }
}
}  // namespace

Json Json::parse(const std::string& text) {
    Parser p{text};
    Json result = p.value();
    p.ws();
    if (p.i != text.size()) p.fail();
    return result;
}

std::string Json::dump(int indent) const {
    std::string out;
    write(out, *this, indent);
    return out;
}

}  // namespace nnl
