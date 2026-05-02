#pragma once

#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <ios>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace magi {
namespace json {

class Value;

using Array = std::vector<Value>;

class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    using ObjectEntry = std::pair<std::string, Value>;
    using Object = std::vector<ObjectEntry>;

    Value() = default;
    Value(std::nullptr_t) {}
    Value(bool b) : type_(Type::Bool), bool_(b) {}
    Value(int i) : type_(Type::Number), number_(static_cast<double>(i)) {}
    Value(long long i) : type_(Type::Number), number_(static_cast<double>(i)) {}
    Value(double d) : type_(Type::Number), number_(d) {}
    Value(const char* s) : type_(Type::String), string_(s) {}
    Value(std::string s) : type_(Type::String), string_(std::move(s)) {}
    Value(Array a) : type_(Type::Array), array_(std::move(a)) {}
    Value(Object o) : type_(Type::Object), object_(std::move(o)) {}

    static Value makeArray() {
        Value v;
        v.type_ = Type::Array;
        return v;
    }

    static Value makeObject() {
        Value v;
        v.type_ = Type::Object;
        return v;
    }

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    bool asBool() const { ensure(Type::Bool); return bool_; }
    double asNumber() const { ensure(Type::Number); return number_; }
    int asInt() const {
        ensure(Type::Number);
        if (!std::isfinite(number_)) {
            throw std::runtime_error("JSON number is not finite");
        }
        if (number_ != std::floor(number_)) {
            throw std::runtime_error("JSON number is not an integer");
        }
        constexpr double kMin = static_cast<double>(std::numeric_limits<int>::min());
        constexpr double kMax = static_cast<double>(std::numeric_limits<int>::max());
        if (number_ < kMin || number_ > kMax) {
            throw std::runtime_error("JSON integer out of int range");
        }
        return static_cast<int>(number_);
    }
    const std::string& asString() const { ensure(Type::String); return string_; }
    const Array& asArray() const { ensure(Type::Array); return array_; }
    Array& asArray() { ensure(Type::Array); return array_; }
    const Object& asObject() const { ensure(Type::Object); return object_; }
    Object& asObject() { ensure(Type::Object); return object_; }

    bool contains(const std::string& key) const {
        if (type_ != Type::Object) return false;
        for (const auto& entry : object_) {
            if (entry.first == key) return true;
        }
        return false;
    }

    const Value& at(const std::string& key) const {
        ensure(Type::Object);
        for (const auto& entry : object_) {
            if (entry.first == key) return entry.second;
        }
        throw std::out_of_range("JSON key not found: " + key);
    }

    Value& operator[](const std::string& key) {
        if (type_ == Type::Null) type_ = Type::Object;
        ensure(Type::Object);
        for (auto& entry : object_) {
            if (entry.first == key) return entry.second;
        }
        object_.emplace_back(key, Value());
        return object_.back().second;
    }

    void push(Value v) {
        if (type_ == Type::Null) type_ = Type::Array;
        ensure(Type::Array);
        array_.push_back(std::move(v));
    }

    static Value parse(const std::string& text);
    static Value loadFile(const std::string& path);

    std::string dump(int indent = 2) const;
    void saveFile(const std::string& path, int indent = 2) const;

private:
    void ensure(Type expected) const {
        if (type_ != expected) {
            throw std::runtime_error("JSON type mismatch");
        }
    }

    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0.0;
    std::string string_;
    Array array_;
    Object object_;
};

namespace detail {

class Parser {
public:
    explicit Parser(const std::string& text) : text_(text) {}

    Value parseRoot() {
        Value v = parseValue();
        skipWs();
        if (pos_ < text_.size()) {
            throw std::runtime_error("Trailing characters after JSON value");
        }
        return v;
    }

private:
    const std::string& text_;
    std::size_t pos_ = 0;

    void skipWs() {
        while (pos_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[pos_]))) {
            ++pos_;
        }
    }

    char peek() {
        skipWs();
        if (pos_ >= text_.size()) {
            throw std::runtime_error("Unexpected end of JSON input");
        }
        return text_[pos_];
    }

    void expect(char c) {
        skipWs();
        if (pos_ >= text_.size() || text_[pos_] != c) {
            throw std::runtime_error(std::string("Expected '") + c + "' in JSON");
        }
        ++pos_;
    }

    Value parseValue() {
        char c = peek();
        if (c == '{') return parseObject();
        if (c == '[') return parseArray();
        if (c == '"') return Value(parseString());
        if (c == 't' || c == 'f') return parseBool();
        if (c == 'n') return parseNull();
        return parseNumber();
    }

    Value parseObject() {
        expect('{');
        Value::Object obj;
        skipWs();
        if (pos_ < text_.size() && text_[pos_] == '}') {
            ++pos_;
            return Value(std::move(obj));
        }
        while (true) {
            std::string key = parseString();
            expect(':');
            Value v = parseValue();
            obj.emplace_back(std::move(key), std::move(v));
            skipWs();
            if (pos_ < text_.size() && text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            expect('}');
            break;
        }
        return Value(std::move(obj));
    }

    Value parseArray() {
        expect('[');
        Array arr;
        skipWs();
        if (pos_ < text_.size() && text_[pos_] == ']') {
            ++pos_;
            return Value(std::move(arr));
        }
        while (true) {
            arr.push_back(parseValue());
            skipWs();
            if (pos_ < text_.size() && text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            expect(']');
            break;
        }
        return Value(std::move(arr));
    }

    std::string parseString() {
        skipWs();
        expect('"');
        std::string out;
        while (pos_ < text_.size() && text_[pos_] != '"') {
            char c = text_[pos_++];
            if (c == '\\') {
                if (pos_ >= text_.size()) throw std::runtime_error("Bad escape sequence");
                char e = text_[pos_++];
                switch (e) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'n': out += '\n'; break;
                    case 't': out += '\t'; break;
                    case 'r': out += '\r'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'u': {
                        if (pos_ + 4 > text_.size()) throw std::runtime_error("Bad \\u escape");
                        // ASCII fallback for the four hex digits
                        std::string hex = text_.substr(pos_, 4);
                        pos_ += 4;
                        int code = std::stoi(hex, nullptr, 16);
                        if (code < 0x80) {
                            out += static_cast<char>(code);
                        } else {
                            // not handling full UTF-8 conversion in milestone 0
                            out += '?';
                        }
                        break;
                    }
                    default:
                        throw std::runtime_error(std::string("Unsupported escape: \\") + e);
                }
            } else {
                out += c;
            }
        }
        if (pos_ >= text_.size()) throw std::runtime_error("Unterminated string");
        ++pos_;
        return out;
    }

    Value parseBool() {
        skipWs();
        if (text_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            return Value(true);
        }
        if (text_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            return Value(false);
        }
        throw std::runtime_error("Invalid boolean literal");
    }

    Value parseNull() {
        skipWs();
        if (text_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            return Value();
        }
        throw std::runtime_error("Invalid null literal");
    }

    Value parseNumber() {
        skipWs();
        std::size_t start = pos_;

        if (pos_ < text_.size() && text_[pos_] == '-') ++pos_;

        if (pos_ >= text_.size()) {
            throw std::runtime_error("Invalid number literal");
        }
        if (text_[pos_] == '0') {
            ++pos_;
        } else if (text_[pos_] >= '1' && text_[pos_] <= '9') {
            while (pos_ < text_.size() &&
                   std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
                ++pos_;
            }
        } else {
            throw std::runtime_error("Invalid number literal: missing digits");
        }

        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            if (pos_ >= text_.size() ||
                !std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
                throw std::runtime_error("Invalid number literal: missing fraction digits");
            }
            while (pos_ < text_.size() &&
                   std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
                ++pos_;
            }
        }

        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) {
                ++pos_;
            }
            if (pos_ >= text_.size() ||
                !std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
                throw std::runtime_error("Invalid number literal: missing exponent digits");
            }
            while (pos_ < text_.size() &&
                   std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
                ++pos_;
            }
        }

        std::string token = text_.substr(start, pos_ - start);
        std::size_t consumed = 0;
        double value = std::stod(token, &consumed);
        if (consumed != token.size()) {
            throw std::runtime_error("Invalid number literal: " + token);
        }
        return Value(value);
    }
};

inline std::string escapeString(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    out += '"';
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\t': out += "\\t"; break;
            case '\r': out += "\\r"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x",
                                  static_cast<unsigned>(static_cast<unsigned char>(c)));
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    out += '"';
    return out;
}

inline void writeIndent(std::ostringstream& out, int indent, int depth) {
    if (indent > 0) {
        out << '\n';
        for (int i = 0; i < depth * indent; ++i) out << ' ';
    }
}

inline void dumpValue(std::ostringstream& out, const Value& v, int indent, int depth) {
    switch (v.type()) {
        case Value::Type::Null:
            out << "null";
            break;
        case Value::Type::Bool:
            out << (v.asBool() ? "true" : "false");
            break;
        case Value::Type::Number: {
            double n = v.asNumber();
            if (std::isfinite(n) && n == static_cast<long long>(n) && std::abs(n) < 1e16) {
                out << static_cast<long long>(n);
            } else {
                out << n;
            }
            break;
        }
        case Value::Type::String:
            out << escapeString(v.asString());
            break;
        case Value::Type::Array: {
            const auto& arr = v.asArray();
            if (arr.empty()) {
                out << "[]";
                break;
            }
            out << '[';
            for (std::size_t i = 0; i < arr.size(); ++i) {
                if (i > 0) out << ',';
                writeIndent(out, indent, depth + 1);
                dumpValue(out, arr[i], indent, depth + 1);
            }
            writeIndent(out, indent, depth);
            out << ']';
            break;
        }
        case Value::Type::Object: {
            const auto& obj = v.asObject();
            if (obj.empty()) {
                out << "{}";
                break;
            }
            out << '{';
            for (std::size_t i = 0; i < obj.size(); ++i) {
                if (i > 0) out << ',';
                writeIndent(out, indent, depth + 1);
                out << escapeString(obj[i].first) << (indent > 0 ? ": " : ":");
                dumpValue(out, obj[i].second, indent, depth + 1);
            }
            writeIndent(out, indent, depth);
            out << '}';
            break;
        }
    }
}

} // namespace detail

inline Value Value::parse(const std::string& text) {
    detail::Parser parser(text);
    return parser.parseRoot();
}

inline Value Value::loadFile(const std::string& path) {
    std::ifstream in(path);
    if (!in.is_open()) {
        throw std::runtime_error("Cannot open file: " + path);
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return parse(buffer.str());
}

inline std::string Value::dump(int indent) const {
    std::ostringstream out;
    detail::dumpValue(out, *this, indent, 0);
    return out.str();
}

inline void Value::saveFile(const std::string& path, int indent) const {
    std::ofstream out(path);
    if (!out.is_open()) {
        throw std::runtime_error("Cannot write file: " + path);
    }
    out << dump(indent);
    out << '\n';
}

} // namespace json
} // namespace magi
