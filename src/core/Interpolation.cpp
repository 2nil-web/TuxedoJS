#include "core/Interpolation.h"
#include "core/Widgets.h"
#include <cmath>
#include <cctype>
#include <limits>
#include <sstream>

namespace sm {

std::string Interpolation::display(const JsonValue& v) {
    if (auto p = std::get_if<std::string>(&v)) return *p;
    if (auto p = std::get_if<bool>(&v)) return *p ? "true" : "false";
    if (auto p = std::get_if<long long>(&v)) return std::to_string(*p);
    if (auto p = std::get_if<double>(&v)) {
        if (*p == std::floor(*p) && std::abs(*p) < 1e15) return std::to_string((long long)*p);
        std::ostringstream oss; oss << *p; return oss.str();
    }
    if (std::holds_alternative<JsonNull>(v)) return "";
    return Json::write(v);
}

namespace {

// Minimal recursive-descent expression parser ( + - * /, parentheses, paths, literals ).
class ExprParser {
public:
    ExprParser(const std::string& s, const JsonObjectOrdered& state, const JsonObjectOrdered& values,
               const JsonObjectOrdered& event)
        : s_(s), state_(state), values_(values), event_(event) {}

    JsonValue parse() {
        JsonValue v = add();
        ws();
        if (pos_ != s_.size()) throw std::runtime_error("unexpected token");
        return v;
    }

private:
    const std::string& s_;
    const JsonObjectOrdered &state_, &values_, &event_;
    size_t pos_ = 0;

    void ws() { while (pos_ < s_.size() && std::isspace((unsigned char)s_[pos_])) ++pos_; }

    static double num(const JsonValue& v) {
        if (auto p = std::get_if<long long>(&v)) return (double)*p;
        if (auto p = std::get_if<double>(&v)) return *p;
        if (auto p = std::get_if<std::string>(&v)) { try { return std::stod(*p); } catch (...) { return 0; } }
        if (auto p = std::get_if<bool>(&v)) return *p ? 1 : 0;
        return 0;
    }

    JsonValue add() {
        JsonValue left = mul();
        for (;;) {
            ws();
            if (pos_ >= s_.size() || (s_[pos_] != '+' && s_[pos_] != '-')) return left;
            char c = s_[pos_++];
            JsonValue right = mul();
            if (c == '+') {
                if (std::holds_alternative<std::string>(left) || std::holds_alternative<std::string>(right))
                    return JsonValue(Interpolation::display(left) + Interpolation::display(right));
                return JsonValue(num(left) + num(right));
            }
            return JsonValue(num(left) - num(right));
        }
    }

    JsonValue mul() {
        JsonValue left = unary();
        for (;;) {
            ws();
            if (pos_ >= s_.size() || (s_[pos_] != '*' && s_[pos_] != '/')) return left;
            char c = s_[pos_++];
            double d = num(unary());
            if (c == '*') return JsonValue(num(left) * d);
            return JsonValue(d == 0 ? std::numeric_limits<double>::quiet_NaN() : num(left) / d);
        }
    }

    JsonValue unary() {
        ws();
        if (pos_ < s_.size() && (s_[pos_] == '-' || s_[pos_] == '+')) {
            bool neg = s_[pos_++] == '-';
            double v = num(unary());
            return JsonValue(neg ? -v : v);
        }
        return primary();
    }

    JsonValue primary() {
        ws();
        if (pos_ >= s_.size()) throw std::runtime_error("unexpected end");
        char c = s_[pos_];
        if (c == '(') {
            ++pos_;
            JsonValue v = add();
            ws();
            if (pos_ >= s_.size() || s_[pos_] != ')') throw std::runtime_error("')' expected");
            ++pos_;
            return v;
        }
        if (c == '"' || c == '\'') return JsonValue(stringLiteral(c));
        if (std::isdigit((unsigned char)c) || (c == '.' && pos_ + 1 < s_.size() && std::isdigit((unsigned char)s_[pos_ + 1])))
            return number();
        size_t start = pos_;
        while (pos_ < s_.size() && (std::isalnum((unsigned char)s_[pos_]) || s_[pos_] == '_' || s_[pos_] == '$' || s_[pos_] == '.')) ++pos_;
        if (start == pos_) throw std::runtime_error("value expected");
        std::string word = s_.substr(start, pos_ - start);
        if (word == "true") return JsonValue(true);
        if (word == "false") return JsonValue(false);
        if (word == "null") return JsonValue(JsonNull{});
        return path(word);
    }

    std::string stringLiteral(char quote) {
        ++pos_;
        std::string out;
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == quote) return out;
            if (c == '\\' && pos_ < s_.size()) {
                char e = s_[pos_++];
                out += e == 'n' ? '\n' : e == 'r' ? '\r' : e == 't' ? '\t' : e;
            } else out += c;
        }
        throw std::runtime_error("unterminated string");
    }

    JsonValue number() {
        size_t start = pos_;
        while (pos_ < s_.size() && std::isdigit((unsigned char)s_[pos_])) ++pos_;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            while (pos_ < s_.size() && std::isdigit((unsigned char)s_[pos_])) ++pos_;
        }
        std::string text = s_.substr(start, pos_ - start);
        if (text.find('.') == std::string::npos) return JsonValue(std::stoll(text));
        return JsonValue(std::stod(text));
    }

    JsonValue path(const std::string& word) {
        size_t dot = word.find('.');
        std::string root = word.substr(0, dot);
        const JsonObjectOrdered* m = root == "state" ? &state_ : root == "values" ? &values_ : root == "event" ? &event_ : nullptr;
        if (!m) return JsonValue(JsonNull{});
        const JsonValue* cur = nullptr;
        size_t from = 0;
        while (dot != std::string::npos) {
            std::string part = word.substr(from, dot - from);
            cur = m->get(part);
            if (!cur || !cur->isObject()) return JsonValue(JsonNull{});
            m = cur->asObject();
            from = dot + 1;
            dot = word.find('.', from);
        }
        cur = m->get(word.substr(from));
        return cur ? *cur : JsonValue(JsonNull{});
    }
};

} // namespace

std::string Interpolation::substitute(const std::string& text, const JsonObjectOrdered& state,
                                      const JsonObjectOrdered& values, const JsonObjectOrdered& event) {
    size_t from = 0;
    std::string out;
    for (;;) {
        size_t start = text.find("{{", from);
        if (start == std::string::npos) { out += text.substr(from); break; }
        size_t end = text.find("}}", start + 2);
        if (end == std::string::npos) { out += text.substr(from); break; }
        out += text.substr(from, start - from);
        std::string expr = text.substr(start + 2, end - start - 2);
        trim(expr);
        try {
            out += display(ExprParser(expr, state, values, event).parse());
        } catch (...) {
            out += text.substr(start, end + 2 - start);
        }
        from = end + 2;
    }
    return out;
}

JsonValue Interpolation::eval(const JsonValue& v, const JsonObjectOrdered& state,
                              const JsonObjectOrdered& values, const JsonObjectOrdered& event) {
    if (auto p = std::get_if<std::string>(&v)) {
        std::string t = *p;
        trim(t);
        if (t.size() > 4 && t.compare(0, 2, "{{") == 0 && t.compare(t.size() - 2, 2, "}}") == 0 &&
            t.find("}}", 2) == t.size() - 2) {
            try { return ExprParser(t.substr(2, t.size() - 4), state, values, event).parse(); }
            catch (...) { return v; }
        }
        return JsonValue(substitute(*p, state, values, event));
    }
    if (v.isObject()) {
        JsonObjectOrdered out;
        for (auto& kv : v.asObject()->items) out.items.push_back({kv.first, eval(kv.second, state, values, event)});
        return JsonValue(out);
    }
    if (v.isArray()) {
        JsonArray out;
        for (auto& e : *v.asArray()) out.push_back(eval(e, state, values, event));
        return JsonValue(out);
    }
    return v;
}

} // namespace sm
