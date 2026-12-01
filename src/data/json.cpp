// SPDX-FileCopyrightText: 2026 Absorb Zero contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace az::data {
namespace {

const JsonValue& null_value() {
    static const JsonValue v;
    return v;
}

// Appends the UTF-8 encoding of a Unicode code point.
void append_utf8(std::string& out, unsigned int cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

class Parser {
public:
    Parser(const std::string& text, std::string* error)
        : text_(text), error_(error) {}

    bool parse(JsonValue* out) {
        skip_ws();
        if (!parse_value(out, 0)) {
            return false;
        }
        skip_ws();
        if (pos_ != text_.size()) {
            fail("trailing data after JSON value");
            return false;
        }
        return true;
    }

private:
    const std::string& text_;
    std::string* error_;
    size_t pos_ = 0;
    bool failed_ = false;

    bool fail(const char* what) {
        if (!failed_) {
            failed_ = true;
            if (error_) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), " at offset %zu", pos_);
                *error_ = std::string(what) + buf;
            }
        }
        return false;
    }

    void skip_ws() {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool literal(const char* word) {
        const size_t n = std::strlen(word);
        if (text_.compare(pos_, n, word) != 0) {
            return fail("invalid literal");
        }
        pos_ += n;
        return true;
    }

    bool parse_value(JsonValue* out, int depth) {
        if (depth > JsonValue::kMaxDepth) {
            return fail("maximum nesting depth exceeded");
        }
        if (pos_ >= text_.size()) {
            return fail("unexpected end of input");
        }
        const char c = text_[pos_];
        switch (c) {
        case '{':
            return parse_object(out, depth);
        case '[':
            return parse_array(out, depth);
        case '"': {
            std::string s;
            if (!parse_string(&s)) {
                return false;
            }
            *out = JsonValue::make_string(std::move(s));
            return true;
        }
        case 't':
            if (!literal("true")) {
                return false;
            }
            *out = JsonValue::make_bool(true);
            return true;
        case 'f':
            if (!literal("false")) {
                return false;
            }
            *out = JsonValue::make_bool(false);
            return true;
        case 'n':
            if (!literal("null")) {
                return false;
            }
            *out = JsonValue();
            return true;
        default:
            return parse_number(out);
        }
    }

    bool parse_object(JsonValue* out, int depth) {
        ++pos_; // '{'
        JsonValue obj = JsonValue::make_object();
        skip_ws();
        if (pos_ < text_.size() && text_[pos_] == '}') {
            ++pos_;
            *out = std::move(obj);
            return true;
        }
        for (;;) {
            skip_ws();
            if (pos_ >= text_.size() || text_[pos_] != '"') {
                return fail("expected object key");
            }
            std::string key;
            if (!parse_string(&key)) {
                return false;
            }
            skip_ws();
            if (pos_ >= text_.size() || text_[pos_] != ':') {
                return fail("expected ':' after object key");
            }
            ++pos_;
            skip_ws();
            JsonValue value;
            if (!parse_value(&value, depth + 1)) {
                return false;
            }
            obj.set(key, std::move(value));
            skip_ws();
            if (pos_ >= text_.size()) {
                return fail("unterminated object");
            }
            if (text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (text_[pos_] == '}') {
                ++pos_;
                *out = std::move(obj);
                return true;
            }
            return fail("expected ',' or '}' in object");
        }
    }

    bool parse_array(JsonValue* out, int depth) {
        ++pos_; // '['
        JsonValue arr = JsonValue::make_array();
        skip_ws();
        if (pos_ < text_.size() && text_[pos_] == ']') {
            ++pos_;
            *out = std::move(arr);
            return true;
        }
        for (;;) {
            skip_ws();
            JsonValue value;
            if (!parse_value(&value, depth + 1)) {
                return false;
            }
            arr.push_back(std::move(value));
            skip_ws();
            if (pos_ >= text_.size()) {
                return fail("unterminated array");
            }
            if (text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (text_[pos_] == ']') {
                ++pos_;
                *out = std::move(arr);
                return true;
            }
            return fail("expected ',' or ']' in array");
        }
    }

    bool hex4(unsigned int* out) {
        if (pos_ + 4 > text_.size()) {
            return fail("truncated \\u escape");
        }
        unsigned int value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[pos_ + i];
            value <<= 4;
            if (c >= '0' && c <= '9') {
                value |= static_cast<unsigned int>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                value |= static_cast<unsigned int>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                value |= static_cast<unsigned int>(c - 'A' + 10);
            } else {
                return fail("invalid hex digit in \\u escape");
            }
        }
        pos_ += 4;
        *out = value;
        return true;
    }

    bool parse_string(std::string* out) {
        ++pos_; // opening quote
        std::string s;
        for (;;) {
            if (pos_ >= text_.size()) {
                return fail("unterminated string");
            }
            const char c = text_[pos_++];
            if (c == '"') {
                *out = std::move(s);
                return true;
            }
            if (c != '\\') {
                if (static_cast<unsigned char>(c) < 0x20) {
                    return fail("unescaped control character in string");
                }
                s.push_back(c);
                continue;
            }
            if (pos_ >= text_.size()) {
                return fail("unterminated escape sequence");
            }
            const char e = text_[pos_++];
            switch (e) {
            case '"': s.push_back('"'); break;
            case '\\': s.push_back('\\'); break;
            case '/': s.push_back('/'); break;
            case 'b': s.push_back('\b'); break;
            case 'f': s.push_back('\f'); break;
            case 'n': s.push_back('\n'); break;
            case 'r': s.push_back('\r'); break;
            case 't': s.push_back('\t'); break;
            case 'u': {
                unsigned int cp = 0;
                if (!hex4(&cp)) {
                    return false;
                }
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    // High surrogate: a low surrogate must follow.
                    if (pos_ + 1 < text_.size() && text_[pos_] == '\\' && text_[pos_ + 1] == 'u') {
                        const size_t save = pos_;
                        pos_ += 2;
                        unsigned int low = 0;
                        if (!hex4(&low)) {
                            return false;
                        }
                        if (low >= 0xDC00 && low <= 0xDFFF) {
                            cp = 0x10000u + ((cp - 0xD800u) << 10) + (low - 0xDC00u);
                        } else {
                            // Not a valid pair: emit the high surrogate alone
                            // and rewind so the low escape is parsed on its own.
                            pos_ = save;
                            cp = 0xFFFD;
                        }
                    } else {
                        cp = 0xFFFD;
                    }
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    // Unpaired low surrogate.
                    cp = 0xFFFD;
                }
                append_utf8(s, cp);
                break;
            }
            default:
                return fail("invalid escape sequence");
            }
        }
    }

    bool parse_number(JsonValue* out) {
        const size_t start = pos_;
        if (pos_ < text_.size() && (text_[pos_] == '-' || text_[pos_] == '+')) {
            ++pos_;
        }
        bool any = false;
        while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
            ++pos_;
            any = true;
        }
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                ++pos_;
                any = true;
            }
        }
        if (!any) {
            return fail("invalid number");
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '-' || text_[pos_] == '+')) {
                ++pos_;
            }
            bool exp_digits = false;
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                ++pos_;
                exp_digits = true;
            }
            if (!exp_digits) {
                return fail("invalid exponent in number");
            }
        }
        const std::string token = text_.substr(start, pos_ - start);
        *out = JsonValue::make_number(std::strtod(token.c_str(), nullptr));
        return true;
    }
};

} // namespace

// ---------------------------------------------------------------------------
// JsonValue
// ---------------------------------------------------------------------------

const JsonValue* JsonValue::member(const std::string& key) const {
    if (type_ != Type::Object) {
        return nullptr;
    }
    auto it = object_.find(key);
    if (it == object_.end()) {
        return nullptr;
    }
    return &it->second;
}

size_t JsonValue::size() const {
    if (type_ == Type::Array) {
        return array_.size();
    }
    if (type_ == Type::Object) {
        return object_.size();
    }
    return 0;
}

const JsonValue& JsonValue::at(size_t i) const {
    if (type_ != Type::Array || i >= array_.size()) {
        return null_value();
    }
    return array_[i];
}

std::string JsonValue::as_string(const std::string& def) const {
    return type_ == Type::String ? string_ : def;
}

double JsonValue::as_double(double def) const {
    return type_ == Type::Number ? number_ : def;
}

bool JsonValue::as_bool(bool def) const {
    return type_ == Type::Bool ? bool_ : def;
}

JsonValue JsonValue::make_object() {
    JsonValue v;
    v.type_ = Type::Object;
    return v;
}

JsonValue JsonValue::make_array() {
    JsonValue v;
    v.type_ = Type::Array;
    return v;
}

JsonValue JsonValue::make_string(std::string s) {
    JsonValue v;
    v.type_ = Type::String;
    v.string_ = std::move(s);
    return v;
}

JsonValue JsonValue::make_number(double d) {
    JsonValue v;
    v.type_ = Type::Number;
    v.number_ = d;
    return v;
}

JsonValue JsonValue::make_bool(bool b) {
    JsonValue v;
    v.type_ = Type::Bool;
    v.bool_ = b;
    return v;
}

void JsonValue::set(const std::string& key, JsonValue value) {
    if (type_ != Type::Object) {
        type_ = Type::Object;
    }
    object_[key] = std::move(value);
}

void JsonValue::push_back(JsonValue value) {
    if (type_ != Type::Array) {
        type_ = Type::Array;
    }
    array_.push_back(std::move(value));
}

// ---------------------------------------------------------------------------
// Parsing
// ---------------------------------------------------------------------------

bool json_parse(const std::string& text, JsonValue* out, std::string* error) {
    if (!out) {
        if (error) {
            *error = "null output value";
        }
        return false;
    }
    if (error) {
        error->clear();
    }
    Parser parser(text, error);
    JsonValue root;
    if (!parser.parse(&root)) {
        if (error && error->empty()) {
            *error = "invalid JSON";
        }
        return false;
    }
    *out = std::move(root);
    return true;
}

// ---------------------------------------------------------------------------
// Writing
// ---------------------------------------------------------------------------

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (const char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default: {
            const unsigned char u = static_cast<unsigned char>(c);
            if (u < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", u);
                out += buf;
            } else {
                out.push_back(c);
            }
            break;
        }
        }
    }
    return out;
}

std::string json_write_string(const std::string& s) {
    return "\"" + json_escape(s) + "\"";
}

std::string json_write_number(double v) {
    if (!std::isfinite(v)) {
        return "null";
    }
    char buf[40];
    if (v == static_cast<double>(static_cast<long long>(v)) &&
        v >= -9.0e15 && v <= 9.0e15) {
        std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v));
    } else {
        std::snprintf(buf, sizeof(buf), "%.10g", v);
    }
    return buf;
}

std::string json_write_object(const std::map<std::string, std::string>& fields) {
    std::string out = "{";
    bool first = true;
    for (const auto& kv : fields) {
        if (!first) {
            out += ",";
        }
        first = false;
        out += json_write_string(kv.first);
        out += ":";
        out += json_write_string(kv.second);
    }
    out += "}";
    return out;
}

std::string json_write_object(const std::map<std::string, double>& fields) {
    std::string out = "{";
    bool first = true;
    for (const auto& kv : fields) {
        if (!first) {
            out += ",";
        }
        first = false;
        out += json_write_string(kv.first);
        out += ":";
        out += json_write_number(kv.second);
    }
    out += "}";
    return out;
}

} // namespace az::data
