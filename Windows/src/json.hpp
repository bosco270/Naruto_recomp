// Minimal JSON value, strict parser and pretty writer with sorted keys.
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace nnl {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool v) : type_(Type::Bool), bool_(v) {}
    Json(int v) : type_(Type::Number), number_(double(v)) {}
    Json(int64_t v) : type_(Type::Number), number_(double(v)) {}
    Json(uint64_t v) : type_(Type::Number), number_(double(v)) {}
    Json(double v) : type_(Type::Number), number_(v) {}
    Json(const char* v) : type_(Type::String), string_(v) {}
    Json(std::string v) : type_(Type::String), string_(std::move(v)) {}
    static Json array() { Json j; j.type_ = Type::Array; return j; }
    static Json object() { Json j; j.type_ = Type::Object; return j; }

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    // Typed accessors throw LauncherError with `what` on type mismatch.
    bool asBool(const char* what) const;
    double asNumber(const char* what) const;
    const std::string& asString(const char* what) const;
    const std::vector<Json>& asArray(const char* what) const;
    const std::map<std::string, Json>& asObject(const char* what) const;
    // Object member, or a null Json when missing.
    const Json& operator[](const std::string& key) const;
    Json& set(const std::string& key, Json value);
    Json& push(Json value);

    static Json parse(const std::string& text);
    std::string dump(int indent = 0) const;

private:
    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0;
    std::string string_;
    std::vector<Json> array_;
    std::map<std::string, Json> object_;
};

}  // namespace nnl
