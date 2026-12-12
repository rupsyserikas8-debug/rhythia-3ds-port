#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace rhythia3ds {

struct JsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string str;
    std::vector<JsonValue> array;
    std::vector<std::pair<std::string, JsonValue>> object;

    bool isNull() const { return type == Type::Null; }
    const JsonValue* find(const std::string& key) const;
    std::string asString(const std::string& fallback = "") const;
    double asNumber(double fallback = 0.0) const;
    long long asInt(long long fallback = 0) const;
};

bool parseJson(const std::string& text, JsonValue& out, std::string* error = nullptr);
std::string jsonEscape(const std::string& s);
std::string jsonStringify(const JsonValue& v);

} // namespace rhythia3ds
