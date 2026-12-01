#include "data/json.h"

#include <cassert>
#include <map>
#include <string>

int main() {
    using az::data::JsonValue;
    JsonValue v;
    std::string err;
    const char* doc = R"({"libraries":[{"id":"abc","name":"Audiobooks","mediaType":"book"}],
                        "total":2,"ok":true,"ratio":0.47,"nothing":null})";
    assert(az::data::json_parse(doc, &v, &err));
    assert(v.is_object());
    assert(v.member("total")->as_double() == 2.0);
    assert(v.member("ok")->as_bool() == true);
    assert(v.member("nothing")->type() == JsonValue::Type::Null);
    const JsonValue* libs = v.member("libraries");
    assert(libs && libs->is_array() && libs->size() == 1);
    assert(libs->at(0).member("name")->as_string() == "Audiobooks");
    assert(v.member("missing") == nullptr);
    // Malformed input must fail cleanly.
    JsonValue bad;
    assert(!az::data::json_parse("{\"a\":", &bad, &err));
    assert(!err.empty());
    // Escapes
    JsonValue e;
    assert(az::data::json_parse("{\"s\":\"a\\\"b\\n\\u00e9\"}", &e, &err));
    assert(e.member("s")->as_string() == "a\"b\né");

    // --- Additional coverage -------------------------------------------

    // Out-of-range array access returns a null value, never a crash.
    assert(v.member("libraries")->at(99).type() == JsonValue::Type::Null);
    // member() on a non-object returns nullptr.
    assert(libs->member("name") == nullptr);
    // as_* fall back to the supplied default on a type mismatch.
    assert(v.member("total")->as_string("fallback") == "fallback");
    assert(v.member("nothing")->as_double(-1.0) == -1.0);
    assert(v.member("nothing")->as_bool(true) == true);

    // Surrogate pairs encode to a single UTF-8 code point.
    JsonValue s;
    assert(az::data::json_parse("{\"s\":\"\\ud83d\\ude00\"}", &s, &err));
    assert(s.member("s")->as_string() == "\xf0\x9f\x98\x80");

    // Numbers: integers, negatives, exponents.
    JsonValue n;
    assert(az::data::json_parse("{\"i\":-3,\"e\":1.5e2,\"f\":0.25}", &n, &err));
    assert(n.member("i")->as_double() == -3.0);
    assert(n.member("e")->as_double() == 150.0);
    assert(n.member("f")->as_double() == 0.25);

    // Empty containers.
    JsonValue empty;
    assert(az::data::json_parse("{\"a\":[],\"b\":{}}", &empty, &err));
    assert(empty.member("a")->is_array() && empty.member("a")->size() == 0);
    assert(empty.member("b")->is_object() && empty.member("b")->size() == 0);

    // Nesting deeper than the depth cap is rejected (hostile input must not
    // exhaust the stack).
    std::string deep;
    for (int i = 0; i < 200; ++i) {
        deep += "[";
    }
    JsonValue deepv;
    assert(!az::data::json_parse(deep, &deepv, &err));
    assert(!err.empty());
    // 64 levels of nesting are still accepted.
    std::string ok_deep;
    for (int i = 0; i < 64; ++i) {
        ok_deep += "[";
    }
    for (int i = 0; i < 64; ++i) {
        ok_deep += "]";
    }
    JsonValue okv;
    assert(az::data::json_parse(ok_deep, &okv, &err));

    // Trailing garbage is rejected.
    JsonValue trail;
    assert(!az::data::json_parse("{} x", &trail, &err));

    // Writer: escaping and object serialization.
    assert(az::data::json_escape("a\"b\\c\nd") == "a\\\"b\\\\c\\nd");
    assert(az::data::json_write_string("hi") == "\"hi\"");
    std::map<std::string, std::string> fields;
    fields["token"] = "abc\"123";
    fields["host"] = "192.168.4.219";
    const std::string obj = az::data::json_write_object(fields);
    JsonValue round;
    assert(az::data::json_parse(obj, &round, &err));
    assert(round.member("token")->as_string() == "abc\"123");
    assert(round.member("host")->as_string() == "192.168.4.219");

    std::map<std::string, double> nums;
    nums["volume"] = 0.5;
    nums["count"] = 3.0;
    const std::string nobj = az::data::json_write_object(nums);
    JsonValue nround;
    assert(az::data::json_parse(nobj, &nround, &err));
    assert(nround.member("volume")->as_double() == 0.5);
    assert(nround.member("count")->as_double() == 3.0);
    assert(az::data::json_write_number(3.0) == "3");
    assert(az::data::json_write_number(0.47) == "0.47");

    return 0;
}
