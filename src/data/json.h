// SPDX-FileCopyrightText: 2026 ShelfCast contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace sc::data {

// A small DOM JSON parser. ShelfCast's ABS responses are shallow enough that
// a full DOM is affordable; values are copied into std::string.
//
// The parser is bounded: nesting deeper than kMaxDepth is rejected so that
// hostile input cannot exhaust the stack.
class JsonValue {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    // Maximum container nesting accepted by json_parse().
    static constexpr int kMaxDepth = 64;

    JsonValue() = default;

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_bool() const { return type_ == Type::Bool; }
    bool is_number() const { return type_ == Type::Number; }
    bool is_string() const { return type_ == Type::String; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_object() const { return type_ == Type::Object; }

    // Object member lookup; nullptr when absent or when this is not an object.
    const JsonValue* member(const std::string& key) const;
    // Element count of an array (0 otherwise) or member count of an object.
    size_t size() const;
    // Array element; a shared Null value is returned when out of range.
    const JsonValue& at(size_t i) const;

    std::string as_string(const std::string& def = "") const;
    double as_double(double def = 0.0) const;
    bool as_bool(bool def = false) const;

    // Building API, used by the writer helpers and by later data-layer code.
    static JsonValue make_object();
    static JsonValue make_array();
    static JsonValue make_string(std::string v);
    static JsonValue make_number(double v);
    static JsonValue make_bool(bool v);

    // Object member assignment (replaces an existing key).
    void set(const std::string& key, JsonValue value);
    // Array element append.
    void push_back(JsonValue value);

private:
    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0.0;
    std::string string_;
    std::vector<JsonValue> array_;
    std::map<std::string, JsonValue> object_;
};

// Parses a complete JSON document. On success writes the root value to *out
// and returns true. On failure returns false and fills *error with a message
// that names the byte offset of the problem (error may be null).
bool json_parse(const std::string& text, JsonValue* out, std::string* error);

// ---------------------------------------------------------------------------
// Writer
// ---------------------------------------------------------------------------

// Escapes a string for use inside JSON string quotes (no quotes added).
// Control characters become \u00XX, the two-character escapes are used where
// JSON defines them, and valid UTF-8 bytes are passed through unchanged.
std::string json_escape(const std::string& s);

// Quotes and escapes a string, producing a complete JSON string literal.
std::string json_write_string(const std::string& s);

// Formats a number as JSON (integral values keep an integral form).
std::string json_write_number(double v);

// Serializes an object of string fields, e.g. the settings file.
std::string json_write_object(const std::map<std::string, std::string>& fields);
// Serializes an object of numeric fields.
std::string json_write_object(const std::map<std::string, double>& fields);

} // namespace sc::data
