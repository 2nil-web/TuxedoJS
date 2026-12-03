#include "core/Json.h"
#include <cctype>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <limits>
#include <sstream>

namespace sm {

const JsonValue* JsonObjectOrdered::get(const std::string& k) const {
    for (auto& kv : items) if (kv.first == k) return &kv.second;
    return nullptr;
}
bool JsonObjectOrdered::has(const std::string& k) const { return get(k) != nullptr; }
void JsonObjectOrdered::set(const std::string& k, JsonValue v) {
    for (auto& kv : items) if (kv.first == k) { kv.second = std::move(v); return; }
    items.push_back({k, std::move(v)});
}

double JsonValue::asNumber(double def) const {
    if (auto p = std::get_if<long long>(this)) return (double)*p;
    if (auto p = std::get_if<double>(this)) return *p;
    return def;
}

namespace {
struct Parser {
    const std::string& s;
    bool json5 = false;
    size_t pos = 0;
    explicit Parser(const std::string& s, bool json5) : s(s), json5(json5) {}

    void skipWs() {
        while (pos < s.size()) {
            const char c = s[pos];
            unsigned cp = 0; size_t len = 0;
            if (decodeUtf8(s, pos, cp, len) && isJson5Space(cp) &&
                (json5 || cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r')) { pos += len; continue; }
            if (json5 && (c == '\a' || c == '\x1b'))
                throw JsonException("raw control character in JSON5 whitespace or comment", pos);
            if (json5 && c == '/' && pos + 1 < s.size()) {
                if (s[pos + 1] == '/') {
                    pos += 2;
                    while (pos < s.size() && lineTerminatorLength(s, pos) == 0) {
                        if (s[pos] == '\a' || s[pos] == '\x1b')
                            throw JsonException("raw control character in JSON5 comment", pos);
                        if (decodeUtf8(s, pos, cp, len)) pos += len; else pos++;
                    }
                    continue;
                }
                if (s[pos + 1] == '*') {
                    pos += 2;
                    while (true) {
                        if (pos + 1 >= s.size()) throw JsonException("unterminated comment", pos);
                        if (s[pos] == '*' && s[pos + 1] == '/') { pos += 2; break; }
                        if (s[pos] == '\a' || s[pos] == '\x1b')
                            throw JsonException("raw control character in JSON5 comment", pos);
                        if (decodeUtf8(s, pos, cp, len)) pos += len; else pos++;
                    }
                    continue;
                }
            }
            break;
        }
    }

    JsonValue readValue(int depth) {
        if (depth > 64) throw JsonException("nesting too deep", pos);
        if (pos >= s.size()) throw JsonException("unexpected end", pos);
        char c = s[pos];
        if (c == '{') return readObject(depth);
        if (c == '[') return readArray(depth);
        if (c == '"') return readString('"');
        if (json5 && c == '\'') return readString('\'');
        if (c == 't') return literal("true", JsonValue(true));
        if (c == 'f') return literal("false", JsonValue(false));
        if (c == 'n') return literal("null", JsonValue(JsonNull{}));
        if (json5 && c == 'I') return literal("Infinity", JsonValue(std::numeric_limits<double>::infinity()));
        if (json5 && c == 'N') return literal("NaN", JsonValue(std::numeric_limits<double>::quiet_NaN()));
        if (json5 && c == '-' && s.compare(pos + 1, 8, "Infinity") == 0) {
            pos += 9;
            return JsonValue(-std::numeric_limits<double>::infinity());
        }
        if (json5 && c == '+' && s.compare(pos + 1, 8, "Infinity") == 0) {
            pos += 9;
            return JsonValue(std::numeric_limits<double>::infinity());
        }
        if (c == '-' || c == '+' || (c >= '0' && c <= '9') || (json5 && c == '.')) return readNumber();
        throw JsonException(std::string("unexpected character '") + c + "'", pos);
    }

    JsonValue literal(const char* word, JsonValue value) {
        size_t n = std::string(word).size();
        if (s.compare(pos, n, word) != 0) throw JsonException("unknown value", pos);
        pos += n;
        return value;
    }

    JsonValue readObject(int depth) {
        JsonObjectOrdered obj;
        pos++; // {
        skipWs();
        if (pos < s.size() && s[pos] == '}') { pos++; return obj; }
        while (true) {
            skipWs();
            if (pos >= s.size()) throw JsonException("string key expected", pos);
            std::string key = readKey();
            skipWs();
            if (pos >= s.size() || s[pos] != ':') throw JsonException("':' expected", pos);
            pos++;
            skipWs();
            obj.items.push_back({std::move(key), readValue(depth + 1)});
            skipWs();
            if (pos >= s.size()) throw JsonException("unexpected end inside the object", pos);
            char c = s[pos];
            if (c == ',') {
                pos++;
                skipWs();
                // JSON5 : {a:1,} est valide.
                if (json5 && pos < s.size() && s[pos] == '}') { pos++; return obj; }
                continue;
            }
            if (c == '}') { pos++; return obj; }
            throw JsonException("',' or '}' expected", pos);
        }
    }

    std::string readKey() {
        if (s[pos] == '"' || (json5 && s[pos] == '\'')) {
            JsonValue v = readString(s[pos]);
            return *v.asString();
        }
        if (!json5) throw JsonException("string key expected", pos);
        // JSON5 IdentifierName : lettre Unicode, '_' ou '$' (ou \uXXXX), puis lettres/chiffres/_/$.
        const size_t start = pos;
        std::string out;
        while (pos < s.size()) {
            if (s[pos] == '\\' && pos + 1 < s.size() && s[pos + 1] == 'u' && pos + 6 <= s.size()) {
                unsigned cp = 0;
                bool ok = true;
                for (int i = 0; i < 4; i++) {
                    int h = hexVal(s[pos + 2 + i]);
                    if (h < 0) { ok = false; break; }
                    cp = (cp << 4) | h;
                }
                if (!ok) throw JsonException("invalid identifier escape", start);
                // Une paire de surrogates represente un seul caractere Unicode (hors BMP).
                if (cp >= 0xD800 && cp <= 0xDBFF && pos + 12 <= s.size() &&
                    s[pos + 6] == '\\' && s[pos + 7] == 'u') {
                    unsigned cp2 = 0; bool ok2 = true;
                    for (int i = 0; i < 4; i++) {
                        int h = hexVal(s[pos + 8 + i]);
                        if (h < 0) { ok2 = false; break; }
                        cp2 = (cp2 << 4) | h;
                    }
                    if (ok2 && cp2 >= 0xDC00 && cp2 <= 0xDFFF) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (cp2 - 0xDC00);
                        pos += 6;
                    }
                }
                if (!(out.empty() ? isIdentifierLetter(cp) : isIdentifierPart(cp)))
                    throw JsonException("invalid identifier escape", start);
                pos += 6;
                appendUtf8(out, cp);
                continue;
            }
            unsigned cp = 0; size_t len = 0;
            if (!decodeUtf8(s, pos, cp, len)) break;
            if (!(out.empty() ? isIdentifierLetter(cp) : isIdentifierPart(cp))) break;
            out.append(s, pos, len);
            pos += len;
        }
        if (out.empty()) throw JsonException("string key expected", start);
        return out;
    }

    JsonValue readArray(int depth) {
        JsonArray arr;
        pos++; // [
        skipWs();
        if (pos < s.size() && s[pos] == ']') { pos++; return arr; }
        while (true) {
            skipWs();
            arr.push_back(readValue(depth + 1));
            skipWs();
            if (pos >= s.size()) throw JsonException("unexpected end inside the array", pos);
            char c = s[pos];
            if (c == ',') {
                pos++;
                skipWs();
                // JSON5 : [1,] est valide.
                if (json5 && pos < s.size() && s[pos] == ']') { pos++; return arr; }
                continue;
            }
            if (c == ']') { pos++; return arr; }
            throw JsonException("',' or ']' expected", pos);
        }
    }

    static int hexVal(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + c - 'a';
        if (c >= 'A' && c <= 'F') return 10 + c - 'A';
        return -1;
    }

    // JSON5 reprend les espaces et les terminateurs de ligne d'ECMAScript 5.1.
    static bool decodeUtf8(const std::string& s, size_t i, unsigned& cp, size_t& len) {
        if (i >= s.size()) return false;
        const auto b = (unsigned char)s[i];
        if (b < 0x80) { cp = b; len = 1; return true; }
        size_t n = 0;
        unsigned min = 0;
        if ((b & 0xE0) == 0xC0) { n = 2; min = 0x80; cp = b & 0x1F; }
        else if ((b & 0xF0) == 0xE0) { n = 3; min = 0x800; cp = b & 0x0F; }
        else if ((b & 0xF8) == 0xF0) { n = 4; min = 0x10000; cp = b & 0x07; }
        else return false;
        if (i + n > s.size()) return false;
        for (size_t k = 1; k < n; k++) {
            const auto c = (unsigned char)s[i + k];
            if ((c & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (c & 0x3F);
        }
        if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        len = n;
        return true;
    }

    static size_t lineTerminatorLength(const std::string& s, size_t i) {
        if (i >= s.size()) return 0;
        if (s[i] == '\n') return 1;
        if (s[i] == '\r') return (i + 1 < s.size() && s[i + 1] == '\n') ? 2 : 1;
        unsigned cp = 0; size_t len = 0;
        if (decodeUtf8(s, i, cp, len) && (cp == 0x2028 || cp == 0x2029)) return len;
        return 0;
    }

    static bool isJson5Space(unsigned cp) {
        if (cp == '\t' || cp == '\n' || cp == '\v' || cp == '\f' || cp == '\r' || cp == ' ') return true;
        // LS et PS sont des LineTerminator, ignorés entre les jetons comme les espaces.
        if (cp == 0x2028 || cp == 0x2029) return true;
        if (cp == 0x00A0 || cp == 0x1680 || cp == 0x202F || cp == 0x205F || cp == 0x3000 || cp == 0xFEFF) return true;
        return (cp >= 0x2000 && cp <= 0x200A); // catégorie Unicode Zs
    }

    // IdentifierName JSON5 : lettres Unicode (approximation des catégories Lu/Ll/Lt/Lm/Lo/Nl),
    // '$', '_' puis chiffres, marques combinantes, connecteurs, ZWNJ et ZWJ.
    static bool isIdentifierLetter(unsigned cp) {
        if (cp == '_' || cp == '$') return true;
        if (cp < 0x80) return std::isalpha((unsigned char)cp) != 0;
        return (cp >= 0x00AA && cp <= 0x02FF) || (cp >= 0x0370 && cp <= 0x052F) ||
               (cp >= 0x0531 && cp <= 0x058F) || (cp >= 0x05D0 && cp <= 0x05EA) ||
               (cp >= 0x0620 && cp <= 0x064A) || (cp >= 0x066E && cp <= 0x06D3) ||
               (cp >= 0x0904 && cp <= 0x0D3A) || (cp >= 0x0E01 && cp <= 0x0FFF) ||
               (cp >= 0x10A0 && cp <= 0x10FF) || (cp >= 0x1E00 && cp <= 0x1FFF) ||
               (cp >= 0x3041 && cp <= 0x30FF) || (cp >= 0x3400 && cp <= 0x4DBF) ||
               (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0xAC00 && cp <= 0xD7A3) ||
               (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0x10000 && cp <= 0x1FFFF);
    }

    static bool isIdentifierDigit(unsigned cp) {
        if (cp >= '0' && cp <= '9') return true;
        return (cp >= 0x0660 && cp <= 0x0669) || (cp >= 0x06F0 && cp <= 0x06F9) ||
               (cp >= 0x0966 && cp <= 0x096F) || (cp >= 0x09E6 && cp <= 0x09EF) ||
               (cp >= 0x0A66 && cp <= 0x0A6F) || (cp >= 0x0E50 && cp <= 0x0E59) ||
               (cp >= 0xFF10 && cp <= 0xFF19);
    }

    static bool isIdentifierPart(unsigned cp) {
        if (isIdentifierLetter(cp) || isIdentifierDigit(cp)) return true;
        if (cp == 0x200C || cp == 0x200D) return true;
        if (cp == 0x203F || cp == 0x2040 || cp == 0x2054 || cp == 0xFE33 || cp == 0xFE34 ||
            (cp >= 0xFE4D && cp <= 0xFE4F) || cp == 0xFF3F) return true;
        return (cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x1AB0 && cp <= 0x1AFF) ||
               (cp >= 0x1DC0 && cp <= 0x1DFF) || (cp >= 0x20D0 && cp <= 0x20FF) ||
               (cp >= 0xFE20 && cp <= 0xFE2F);
    }

    void appendUtf8(std::string& out, unsigned cp) {
        if (cp < 0x80) out += (char)cp;
        else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
        else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
    }

    JsonValue readString(char quote) {
        pos++; // quote d'ouverture
        std::string out;
        while (true) {
            if (pos >= s.size()) throw JsonException("unterminated string", pos);
            unsigned char c = (unsigned char)s[pos++];
            if (c == (unsigned char)quote) return out;
            if (c == '\\') {
                if (pos >= s.size()) throw JsonException("incomplete escape", pos);
                char e = s[pos++];
                const size_t lt = json5 ? lineTerminatorLength(s, pos - 1) : 0;
                if (lt) {
                    // JSON5 : continuation de ligne (LF, CR, CRLF, LS ou PS), aucun caractère ajouté.
                    pos = pos - 1 + lt;
                    continue;
                }
                switch (e) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    case '\'':
                        if (!json5) throw JsonException("unknown escape '\\''", pos - 1);
                        out += '\'';
                        break;
                    case 'v':
                        if (!json5) throw JsonException("unknown escape '\\v'", pos - 1);
                        out += '\v';
                        break;
                    case '0':
                        if (!json5 || (pos < s.size() && s[pos] >= '0' && s[pos] <= '9'))
                            throw JsonException("invalid \\0 escape", pos - 1);
                        out += '\0';
                        break;
                    case 'x': {
                        if (!json5) throw JsonException("unknown escape '\\x'", pos - 1);
                        if (pos + 2 > s.size()) throw JsonException("incomplete \\x sequence", pos);
                        int h1 = hexVal(s[pos]), h2 = hexVal(s[pos + 1]);
                        if (h1 < 0 || h2 < 0) throw JsonException("invalid \\x sequence", pos);
                        out += (char)((h1 << 4) | h2);
                        pos += 2;
                        break;
                    }
                    case 'u': {
                        // JSON5 suit ECMAScript 5.1 : uniquement \\uXXXX (pas de \\u{...}).
                        if (pos + 4 > s.size()) throw JsonException("incomplete \\u sequence", pos);
                        unsigned cp = 0;
                        for (int i = 0; i < 4; i++) {
                            int h = hexVal(s[pos + i]);
                            if (h < 0) throw JsonException("invalid \\u sequence", pos);
                            cp = (cp << 4) | h;
                        }
                        pos += 4;
                        // surrogate pair
                        if (cp >= 0xD800 && cp <= 0xDBFF && pos + 6 <= s.size() && s[pos] == '\\' && s[pos + 1] == 'u') {
                            unsigned cp2 = 0; bool ok = true;
                            for (int i = 0; i < 4; i++) { int h = hexVal(s[pos + 2 + i]); if (h < 0) { ok = false; break; } cp2 = (cp2 << 4) | h; }
                            if (ok && cp2 >= 0xDC00 && cp2 <= 0xDFFF) { cp = 0x10000 + ((cp - 0xD800) << 10) + (cp2 - 0xDC00); pos += 6; }
                        }
                        appendUtf8(out, cp);
                        break;
                    }
                    default:
                        // JSON5 : NonEscapeCharacter — tout caractère sauf les EscapeCharacter,
                        // les terminateurs de ligne et les caractères de contrôle du protocole.
                        if (!json5 || isIdentifierDigit((unsigned char)e) || e == 'x' || e == 'u' ||
                            e == '\a' || e == '\x1b' || lineTerminatorLength(s, pos - 1))
                            throw JsonException(std::string("unknown escape '\\") + e + "'", pos - 1);
                        out += e;
                        break;
                }
            } else {
                if (json5) {
                    // Le protocole interdit BEL et ESC bruts dans les blocs.
                    if (c == '\a' || c == '\x1b')
                        throw JsonException("raw control character in JSON5 string", pos - 1);
                } else if (c < 0x20) {
                    throw JsonException("control character in string", pos - 1);
                }
                out += (char)c;
            }
        }
    }

    JsonValue readNumber() {
        size_t start = pos;
        bool isFloat = false;
        if (s[pos] == '+') {
            if (!json5) throw JsonException("unexpected character '+'", pos);
            pos++;
        } else if (s[pos] == '-') pos++;

        if (json5 && pos + 1 < s.size() && s[pos] == '0' && (s[pos + 1] == 'x' || s[pos + 1] == 'X')) {
            pos += 2;
            const size_t digitsStart = pos;
            unsigned long long v = 0;
            bool overflow = false;
            while (pos < s.size() && hexVal(s[pos]) >= 0) {
                const auto h = (unsigned long long)hexVal(s[pos]);
                if (!overflow) {
                    if (v > (std::numeric_limits<unsigned long long>::max() - h) / 16ULL) overflow = true;
                    else v = v * 16ULL + h;
                }
                pos++;
            }
            if (pos == digitsStart) throw JsonException("invalid number", start);
            const bool negative = (s[start] == '-');
            if (overflow) {
                long double d = 0.0L;
                for (size_t i = digitsStart; i < pos; i++) d = d * 16.0L + hexVal(s[i]);
                return JsonValue((double)(negative ? -d : d));
            }
            const auto limit = (unsigned long long)std::numeric_limits<long long>::max();
            if (!negative) {
                if (v > limit) return JsonValue((double)v);
                return JsonValue((long long)v);
            }
            if (v > limit + 1ULL) return JsonValue(-(double)v);
            if (v == limit + 1ULL) return JsonValue(std::numeric_limits<long long>::min());
            return JsonValue(-(long long)v);
        }

        const size_t intStart = pos;
        while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') pos++;
        const size_t intDigits = pos - intStart;
        if (intDigits == 0 && !(json5 && pos < s.size() && s[pos] == '.'))
            throw JsonException("invalid number", start);
        if (intDigits > 1 && s[intStart] == '0')
            throw JsonException("leading zero in number", start);
        if (pos < s.size() && s[pos] == '.') {
            if (!json5 && intDigits == 0) throw JsonException("invalid number", start);
            isFloat = true;
            pos++;
            const size_t fracStart = pos;
            while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') pos++;
            // JSON5 autorise 1. mais pas . ; JSON strict exige au moins un chiffre après le point.
            if (json5 ? (intDigits == 0 && pos == fracStart) : (pos == fracStart))
                throw JsonException("invalid number", start);
        }
        if (pos < s.size() && (s[pos] == 'e' || s[pos] == 'E')) {
            isFloat = true;
            pos++;
            if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) pos++;
            const size_t expStart = pos;
            while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') pos++;
            if (pos == expStart) throw JsonException("invalid number", start);
        }
        std::string t = s.substr(start, pos - start);
        if (isFloat) {
            try { return std::stod(t); } catch (...) { throw JsonException("invalid number", start); }
        }
        try {
            size_t idx = 0; long long v = std::stoll(t, &idx);
            if (idx == t.size()) return v;
        } catch (...) {}
        try { return std::stod(t); } catch (...) { throw JsonException("invalid number", start); }
    }
};

void writeString(std::string& out, const std::string& s) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) { char buf[8]; std::snprintf(buf, sizeof(buf), "\\u%04x", c); out += buf; }
                else out += (char)c;
        }
    }
    out += '"';
}

void writeValue(std::string& out, const JsonValue& v) {
    if (std::holds_alternative<JsonNull>(v)) { out += "null"; return; }
    if (auto p = std::get_if<bool>(&v)) { out += *p ? "true" : "false"; return; }
    if (auto p = std::get_if<long long>(&v)) { out += std::to_string(*p); return; }
    if (auto p = std::get_if<double>(&v)) {
        double d = *p;
        if (std::isnan(d) || std::isinf(d)) { out += "null"; return; }
        if (d == std::floor(d) && std::abs(d) < 1e15) { out += std::to_string((long long)d); return; }
        std::ostringstream oss; oss << std::setprecision(15) << d; out += oss.str(); return;
    }
    if (auto p = std::get_if<std::string>(&v)) { writeString(out, *p); return; }
    if (auto p = std::get_if<JsonArray>(&v)) {
        out += '['; bool first = true;
        for (auto& x : *p) { if (!first) out += ','; first = false; writeValue(out, x); }
        out += ']'; return;
    }
    if (auto p = std::get_if<JsonObjectOrdered>(&v)) {
        out += '{'; bool first = true;
        for (auto& kv : p->items) { if (!first) out += ','; first = false; writeString(out, kv.first); out += ':'; writeValue(out, kv.second); }
        out += '}'; return;
    }
}
} // namespace

JsonValue Json::parse(const std::string& text, bool json5) {
    Parser p(text, json5);
    p.skipWs();
    JsonValue v = p.readValue(0);
    p.skipWs();
    if (p.pos != text.size()) throw JsonException("unexpected content after the JSON value", p.pos);
    return v;
}

std::string Json::write(const JsonValue& v) { std::string out; writeValue(out, v); return out; }

} // namespace sm
