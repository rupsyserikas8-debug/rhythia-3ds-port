#include "json.hpp"

#include <cctype>
#include <cstdlib>

namespace rhythia3ds {
namespace {

struct Parser {
    const char* p;
    const char* end;
    std::string* error;

    bool fail(const char* msg) {
        if (error && error->empty()) *error = msg;
        return false;
    }

    void skipWs() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p;
    }

    void appendUtf8(std::string& out, unsigned cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    bool parseHex4(unsigned& out) {
        if (end - p < 4) return fail("bad \\u escape");
        out = 0;
        for (int i = 0; i < 4; ++i) {
            char c = *p++;
            out <<= 4;
            if (c >= '0' && c <= '9') out |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') out |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= static_cast<unsigned>(c - 'A' + 10);
            else return fail("bad hex digit");
        }
        return true;
    }

    bool parseStringRaw(std::string& out) {
        if (p >= end || *p != '"') return fail("expected string");
        ++p;
        out.clear();
        while (true) {
            if (p >= end) return fail("unterminated string");
            char c = *p++;
            if (c == '"') break;
            if (c == '\\') {
                if (p >= end) return fail("unterminated escape");
                char e = *p++;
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
                        unsigned cp = 0;
                        if (!parseHex4(cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            if (end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                                p += 2;
                                unsigned lo = 0;
                                if (!parseHex4(lo)) return false;
                                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                                } else {
                                    cp = 0xFFFD;
                                }
                            } else {
                                cp = 0xFFFD;
                            }
                        }
                        appendUtf8(out, cp);
                        break;
                    }
                    default: return fail("unknown escape");
                }
            } else {
                out += c;
            }
        }
        return true;
    }

    bool parseValue(JsonValue& out) {
        skipWs();
        if (p >= end) return fail("unexpected end");
        char c = *p;
        if (c == '{') {
            ++p;
            out.type = JsonValue::Type::Object;
            out.object.clear();
            skipWs();
            if (p < end && *p == '}') { ++p; return true; }
            while (true) {
                skipWs();
                std::string key;
                if (!parseStringRaw(key)) return false;
                skipWs();
                if (p >= end || *p != ':') return fail("expected ':'");
                ++p;
                JsonValue val;
                if (!parseValue(val)) return false;
                out.object.emplace_back(key, std::move(val));
                skipWs();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == '}') { ++p; break; }
                return fail("expected ',' or '}'");
            }
            return true;
        }
        if (c == '[') {
            ++p;
            out.type = JsonValue::Type::Array;
            out.array.clear();
            skipWs();
            if (p < end && *p == ']') { ++p; return true; }
            while (true) {
                JsonValue val;
                if (!parseValue(val)) return false;
                out.array.push_back(std::move(val));
                skipWs();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == ']') { ++p; break; }
                return fail("expected ',' or ']'");
            }
            return true;
        }
        if (c == '"') {
            out.type = JsonValue::Type::String;
            return parseStringRaw(out.str);
        }
        if (c == 't') {
            if (end - p >= 4 && p[0] == 't' && p[1] == 'r' && p[2] == 'u' && p[3] == 'e') {
                p += 4;
                out.type = JsonValue::Type::Bool;
                out.boolean = true;
                return true;
            }
            return fail("bad literal");
        }
        if (c == 'f') {
            if (end - p >= 5 && p[0] == 'f' && p[1] == 'a' && p[2] == 'l' && p[3] == 's' &&
                p[4] == 'e') {
                p += 5;
                out.type = JsonValue::Type::Bool;
                out.boolean = false;
                return true;
            }
            return fail("bad literal");
        }
        if (c == 'n') {
            if (end - p >= 4 && p[0] == 'n' && p[1] == 'u' && p[2] == 'l' && p[3] == 'l') {
                p += 4;
                out.type = JsonValue::Type::Null;
                return true;
            }
            return fail("bad literal");
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            char* eptr = nullptr;
            std::string slice(p, end);
            double v = std::strtod(slice.c_str(), &eptr);
            if (eptr == slice.c_str()) return fail("bad number");
            p += (eptr - slice.c_str());
            out.type = JsonValue::Type::Number;
            out.number = v;
            return true;
        }
        return fail("unexpected character");
    }
};

} // namespace

const JsonValue* JsonValue::find(const std::string& key) const {
    if (type != Type::Object) return nullptr;
    for (const auto& kv : object) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

std::string JsonValue::asString(const std::string& fallback) const {
    if (type == Type::String) return str;
    if (type == Type::Number) return std::to_string(number);
    if (type == Type::Bool) return boolean ? "true" : "false";
    return fallback;
}

double JsonValue::asNumber(double fallback) const {
    if (type == Type::Number) return number;
    if (type == Type::String) {
        char* eptr = nullptr;
        double v = std::strtod(str.c_str(), &eptr);
        if (eptr != str.c_str()) return v;
    }
    if (type == Type::Bool) return boolean ? 1.0 : 0.0;
    return fallback;
}

long long JsonValue::asInt(long long fallback) const {
    return static_cast<long long>(asNumber(static_cast<double>(fallback)));
}

bool parseJson(const std::string& text, JsonValue& out, std::string* error) {
    Parser parser{text.data(), text.data() + text.size(), error};
    out = JsonValue{};
    if (!parser.parseValue(out)) return false;
    parser.skipWs();
    if (parser.p != parser.end) {
        if (error && error->empty()) *error = "trailing data after JSON value";
        return false;
    }
    return true;
}

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    const char* hex = "0123456789abcdef";
                    out += "\\u00";
                    out += hex[(static_cast<unsigned char>(c) >> 4) & 0xF];
                    out += hex[static_cast<unsigned char>(c) & 0xF];
                } else {
                    out += c;
                }
        }
    }
    return out;
}

std::string jsonStringify(const JsonValue& v) {
    switch (v.type) {
        case JsonValue::Type::Null: return "null";
        case JsonValue::Type::Bool: return v.boolean ? "true" : "false";
        case JsonValue::Type::Number: {
            if (v.number == static_cast<long long>(v.number) && v.number < 9.0e15 &&
                v.number > -9.0e15) {
                return std::to_string(static_cast<long long>(v.number));
            }
            char buf[40];
            std::snprintf(buf, sizeof(buf), "%.17g", v.number);
            return buf;
        }
        case JsonValue::Type::String: return "\"" + jsonEscape(v.str) + "\"";
        case JsonValue::Type::Array: {
            std::string out = "[";
            for (size_t i = 0; i < v.array.size(); ++i) {
                if (i) out += ",";
                out += jsonStringify(v.array[i]);
            }
            out += "]";
            return out;
        }
        case JsonValue::Type::Object: {
            std::string out = "{";
            for (size_t i = 0; i < v.object.size(); ++i) {
                if (i) out += ",";
                out += "\"" + jsonEscape(v.object[i].first) + "\":" +
                       jsonStringify(v.object[i].second);
            }
            out += "}";
            return out;
        }
    }
    return "null";
}

} // namespace rhythia3ds
