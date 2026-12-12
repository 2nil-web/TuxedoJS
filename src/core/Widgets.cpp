#include "core/Widgets.h"
#include "core/Version.h"
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sstream>

namespace sm {

// ---------------------------------------------------------------------------
// Layout helpers
// ---------------------------------------------------------------------------

void trim(std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    s = s.substr(a, b - a);
}

std::string breakpointOf(int width) {
    if (width < 480) return "xs";
    if (width < 768) return "sm";
    if (width < 1024) return "md";
    if (width < 1280) return "lg";
    return "xl";
}

int breakpointRank(const std::string& name) {
    if (name == "xs") return 0;
    if (name == "sm") return 1;
    if (name == "md") return 2;
    if (name == "lg") return 3;
    if (name == "xl") return 4;
    return -1;
}

static const char* breakpointName(int rank) {
    static const char* names[] = {"xs", "sm", "md", "lg", "xl"};
    if (rank < 0) rank = 0;
    if (rank > 4) rank = 4;
    return names[rank];
}

int resolveInt(const JsonValue& v, const std::string& breakpoint, int def) {
    if (auto p = std::get_if<long long>(&v)) return (int)*p;
    if (auto p = std::get_if<double>(&v)) return (int)std::llround(*p);
    if (v.isObject()) {
        const int rank = std::max(0, breakpointRank(breakpoint));
        // Nearest value at or below the current breakpoint wins.
        for (int r = rank; r >= 0; --r) {
            if (const JsonValue* x = v.asObject()->get(breakpointName(r))) {
                if (x->isNumber()) return (int)std::llround(x->asNumber());
            }
        }
        for (int r = rank + 1; r <= 4; ++r) {
            if (const JsonValue* x = v.asObject()->get(breakpointName(r))) {
                if (x->isNumber()) return (int)std::llround(x->asNumber());
            }
        }
    }
    return def;
}

std::string resolveToken(const JsonValue& v, const std::string& breakpoint, const std::string& def) {
    if (auto p = std::get_if<std::string>(&v)) return *p;
    if (v.isObject()) {
        const int rank = std::max(0, breakpointRank(breakpoint));
        for (int r = rank; r >= 0; --r) {
            if (const JsonValue* x = v.asObject()->get(breakpointName(r))) {
                if (auto s = std::get_if<std::string>(x)) return *s;
            }
        }
        for (int r = rank + 1; r <= 4; ++r) {
            if (const JsonValue* x = v.asObject()->get(breakpointName(r))) {
                if (auto s = std::get_if<std::string>(x)) return *s;
            }
        }
    }
    return def;
}

LayoutSpec parseLayout(const JsonObjectOrdered& m) {
    LayoutSpec out;
    auto lower = [](std::string s) { for (char& c : s) c = (char)std::tolower((unsigned char)c); return s; };
    out.type = lower(Fields::str(m, "type", "flow"));
    if (auto v = m.get("columns")) out.columns = *v;
    if (auto v = m.get("gap")) out.gap = *v;
    out.align = lower(Fields::str(m, "align"));
    out.density = lower(Fields::str(m, "density"));
    out.scroll = lower(Fields::str(m, "scroll"));
    return out;
}

int layoutColumns(const JsonObjectOrdered& layout, const std::string& breakpoint) {
    if (auto v = layout.get("columns")) return std::max(1, resolveInt(*v, breakpoint, 1));
    return 1;
}

Theme parseTheme(const JsonObjectOrdered& m) {
    Theme out;
    out.accent = Fields::str(m, "accent");
    out.radius = Fields::str(m, "radius");
    out.spacing = Fields::str(m, "spacing");
    out.density = Fields::str(m, "density");
    return out;
}

std::string isoNow() {
    std::time_t now = std::time(nullptr);
    std::tm tmv{};
#if defined(_WIN32)
    gmtime_s(&tmv, &now);
#else
    gmtime_r(&now, &tmv);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tmv);
    return buf;
}

// ---------------------------------------------------------------------------
// Handlers
// ---------------------------------------------------------------------------

static Handler parseHandler(const JsonObjectOrdered& m) {
    Handler h;
    h.match = Fields::str(m, "match", "*");
    if (h.match.empty()) h.match = "*";
    h.lang = Fields::str(m, "lang", "js");
    for (char& c : h.lang) c = (char)std::tolower((unsigned char)c);
    if (auto c = m.get("code")) h.code = *c;
    if (auto c = m.get("call")) {
        if (auto s = std::get_if<std::string>(c)) h.call = *s;
    }
    if (auto c = m.get("timeout")) h.timeout = *c;
    if (auto c = m.get("permissions")) h.permissions = *c;
    return h;
}

HandlerList parseHandlers(const JsonValue& value) {
    HandlerList out;
    if (value.isObject()) out.push_back(parseHandler(*value.asObject()));
    else if (value.isArray()) {
        for (const auto& e : *value.asArray())
            if (e.isObject()) out.push_back(parseHandler(*e.asObject()));
    }
    return out;
}

HandlerList Widget::handlersFor(const std::string& event) const {
    if (const JsonValue* v = onEvents.get(event)) return parseHandlers(*v);
    return {};
}

// ---------------------------------------------------------------------------
// Fields
// ---------------------------------------------------------------------------

std::optional<std::string> Fields::display(const JsonValue& v) {
    if (std::holds_alternative<JsonNull>(v)) return std::nullopt;
    if (auto p = std::get_if<std::string>(&v)) return *p;
    if (auto p = std::get_if<bool>(&v)) return *p ? std::string("true") : std::string("false");
    if (auto p = std::get_if<long long>(&v)) return std::to_string(*p);
    if (auto p = std::get_if<double>(&v)) {
        double d = *p;
        if (d == std::floor(d) && std::abs(d) < 1e15) return std::to_string((long long)d);
        std::ostringstream oss; oss << d; return oss.str();
    }
    return Json::write(v);
}

std::string Fields::str(const JsonObjectOrdered& m, const std::string& key, const std::string& def) {
    auto v = m.get(key);
    if (!v) return def;
    return display(*v).value_or(def);
}
bool Fields::boolean(const JsonObjectOrdered& m, const std::string& key, bool def) {
    auto v = m.get(key);
    if (!v) return def;
    if (auto b = v->asBool()) return *b;
    return def;
}
std::optional<double> Fields::num(const JsonObjectOrdered& m, const std::string& key) {
    auto v = m.get(key);
    if (!v) return std::nullopt;
    if (v->isNumber()) return v->asNumber();
    return std::nullopt;
}

static std::string toLower(std::string s){ for(char& c:s) c=(char)std::tolower((unsigned char)c); return s; }

// ---------------------------------------------------------------------------
// Widget parsing
// ---------------------------------------------------------------------------

static void parseCommon(Widget& w, const JsonObjectOrdered& m) {
    w.id = Fields::str(m, "id");
    if (auto v = m.get("span")) w.span = *v;
    if (auto v = m.get("order")) w.order = *v;
    // Keep show/hide present as explicit values (including empty string) so
    // a setWidget patch can clear them back to "always visible".
    if (auto v = m.get("show")) w.show = toLower(Fields::display(*v).value_or(""));
    if (auto v = m.get("hide")) w.hide = toLower(Fields::display(*v).value_or(""));
    w.grow = Fields::boolean(m, "grow");
    w.klass = Fields::str(m, "class");
    if (auto v = m.get("on"); v && v->isObject()) w.onEvents = *v->asObject();
}

std::vector<JsonValue> WidgetParser::documentsOf(const JsonObjectOrdered& block) {
    std::vector<JsonValue> out;
    auto wv = block.get("widgets");
    if (wv && wv->isArray()) {
        for (const auto& e : *wv->asArray()) out.push_back(e);
        return out;
    }
    if (block.has("type")) out.push_back(JsonValue(block));
    return out;
}

std::vector<WidgetPtr> WidgetParser::parseList(const std::vector<JsonValue>& docs) {
    std::vector<WidgetPtr> out;
    for (const auto& e : docs) {
        if (e.isObject()) out.push_back(parse(*e.asObject()));
        else out.push_back(std::make_shared<UnknownW>("?"));
    }
    return out;
}

std::vector<WidgetPtr> WidgetParser::widgetsOf(const JsonObjectOrdered& block) {
    return parseList(documentsOf(block));
}

static std::optional<Option> parseOption(const JsonValue& o) {
    if (o.isNull()) return std::nullopt;
    if (o.isObject()) {
        auto& m = *o.asObject();
        std::string value = Fields::str(m, "value", Fields::str(m, "label"));
        return Option{Fields::str(m, "label", value), value};
    }
    auto d = Fields::display(o);
    if (!d) return std::nullopt;
    return Option{*d, *d};
}

static std::vector<std::pair<std::string,std::string>> parseKv(const JsonValue* items) {
    std::vector<std::pair<std::string,std::string>> out;
    if (!items) return out;
    if (items->isObject()) {
        for (auto& kv : items->asObject()->items) out.push_back({kv.first, Fields::display(kv.second).value_or("")});
        return out;
    }
    if (items->isArray()) {
        for (auto& e : *items->asArray()) {
            if (e.isObject()) { auto& m = *e.asObject(); out.push_back({Fields::str(m,"k"), Fields::str(m,"v")}); }
            else if (e.isArray()) { auto& a = *e.asArray(); out.push_back({a.size()>0?Fields::display(a[0]).value_or(""):"", a.size()>1?Fields::display(a[1]).value_or(""):""}); }
        }
    }
    return out;
}

WidgetPtr WidgetParser::parse(const JsonObjectOrdered& m) {
    const std::string typ = toLower(Fields::str(m, "type"));
    auto finish = [&m](WidgetPtr w) { parseCommon(*w, m); return w; };

    if (typ == "text") return finish(std::make_shared<TextW>(Fields::str(m,"text"), toLower(Fields::str(m,"style","normal"))));
    if (typ == "divider") return finish(std::make_shared<DividerW>());
    if (typ == "table") {
        auto t = std::make_shared<TableW>();
        t->dense = Fields::boolean(m, "dense");
        if (auto c = m.get("columns"); c && c->isArray()) for (auto& x : *c->asArray()) t->columns.push_back(Fields::display(x).value_or(""));
        if (auto r = m.get("rows"); r && r->isArray()) for (auto& row : *r->asArray()) {
            std::vector<std::string> rr;
            if (row.isArray()) for (auto& x : *row.asArray()) rr.push_back(Fields::display(x).value_or(""));
            else rr.push_back(Fields::display(row).value_or(""));
            t->rows.push_back(std::move(rr));
        }
        return finish(t);
    }
    if (typ == "kv") { auto k = std::make_shared<KvW>(); k->items = parseKv(m.get("items")); return finish(k); }
    if (typ == "button") {
        auto b = std::make_shared<ButtonW>();
        b->label = Fields::str(m, "label");
        b->id = Fields::str(m, "id", b->label);
        if (b->label.empty()) b->label = b->id;
        if (m.has("send")) b->send = Fields::str(m, "send");
        b->newline = Fields::boolean(m, "newline", true);
        b->style = toLower(Fields::str(m, "style", "primary"));
        if (auto cv = m.get("confirm")) {
            if (cv->isNull() || (cv->isBool() && !*cv->asBool())) { /* no confirm */ }
            else if (cv->isBool() && *cv->asBool()) b->confirm = std::string("");
            else b->confirm = Fields::display(*cv);
        }
        if (auto iv = m.get("icon"); iv && iv->isString()) b->icon = Icons::parse(*iv->asString());
        return finish(b);
    }
    if (typ == "input") {
        auto i = std::make_shared<InputW>();
        i->label = Fields::str(m,"label"); i->placeholder = Fields::str(m,"placeholder");
        i->defaultValue = Fields::str(m,"default");
        i->secret = Fields::boolean(m,"secret"); i->numeric = Fields::boolean(m,"numeric");
        i->kind = toLower(Fields::str(m,"kind","text"));
        if (i->secret) i->kind = "password";
        if (i->numeric) i->kind = "number";
        if (i->kind != "text" && i->kind != "password" && i->kind != "number" &&
            i->kind != "email" && i->kind != "search") i->kind = "text";
        if (auto wv = m.get("width")) { if (wv->isString() || wv->isNumber()) { auto d = Fields::display(*wv); if (d) i->width = *d; } }
        return finish(i);
    }
    if (typ == "select") {
        auto s = std::make_shared<SelectW>();
        s->label = Fields::str(m,"label"); s->defaultValue = Fields::str(m,"default");
        if (auto ov = m.get("options"); ov && ov->isArray()) for (auto& o : *ov->asArray()) if (auto op = parseOption(o)) s->options.push_back(*op);
        return finish(s);
    }
    if (typ == "checkbox") {
        auto c = std::make_shared<CheckboxW>();
        c->label=Fields::str(m,"label"); c->defaultValue=Fields::boolean(m,"default");
        return finish(c);
    }
    if (typ == "progress") {
        auto p = std::make_shared<ProgressW>();
        p->label = Fields::str(m,"label"); p->text = Fields::str(m,"text");
        auto v = Fields::num(m,"value");
        if (!v) { auto pct = Fields::num(m,"percent"); if (pct) v = *pct / 100.0; }
        if (v) p->fraction = (float)std::clamp(*v, 0.0, 1.0);
        return finish(p);
    }
    if (typ == "image") {
        auto im = std::make_shared<ImageW>();
        im->src = Fields::str(m, "src");
        im->alt = Fields::str(m, "alt");
        if (!im->src.empty()) im->icon = Icons::parse(im->src);
        if (auto w = Fields::num(m, "width")) im->width = (int)std::max(0.0, *w);
        return finish(im);
    }
    if (typ == "row" || typ == "column" || typ == "grid" || typ == "tabs") {
        auto c = std::make_shared<ContainerW>(typ, Fields::str(m, "label"));
        if (auto v = m.get("columns")) c->columns = *v;
        if (auto cv = m.get("children"); cv && cv->isArray()) {
            std::vector<JsonValue> docs;
            for (const auto& e : *cv->asArray()) docs.push_back(e);
            c->children = parseList(docs);
        }
        return finish(c);
    }
    return finish(std::make_shared<UnknownW>(typ));
}

bool WidgetParser::visibleAt(const Widget& w, const std::string& breakpoint) {
    const int rank = std::max(0, breakpointRank(breakpoint));
    if (!w.show.empty()) {
        const int min = breakpointRank(w.show);
        if (min >= 0 && rank < min) return false;
    }
    if (!w.hide.empty()) {
        const int max = breakpointRank(w.hide);
        if (max >= 0 && rank > max) return false;
    }
    return true;
}

int WidgetParser::orderAt(const Widget& w, const std::string& breakpoint, int fallback) {
    if (w.order.isNull()) return fallback;
    if (w.order.isNumber()) return (int)std::llround(w.order.asNumber());
    if (w.order.isObject()) return resolveInt(w.order, breakpoint, fallback);
    return fallback;
}

// ---------------------------------------------------------------------------
// Responses
// ---------------------------------------------------------------------------

std::string Responses::nowStamp() { return isoNow(); }

JsonValue Responses::viewportJson(const Viewport& vp, bool withSize) {
    JsonObjectOrdered o;
    if (withSize) {
        o.items.push_back({"width", (long long)vp.width});
        o.items.push_back({"height", (long long)vp.height});
    }
    o.items.push_back({"breakpoint", vp.breakpoint.empty() ? breakpointOf(vp.width) : vp.breakpoint});
    return JsonValue(o);
}

static void addCommon(JsonObjectOrdered& o, const Viewport& vp, const std::string& t) {
    o.items.push_back({"viewport", Responses::viewportJson(vp, false)});
    o.items.push_back({"t", t.empty() ? isoNow() : t});
}

std::string Responses::hello(const Viewport& vp) {
    JsonObjectOrdered o;
    o.items = {
        {"event", "hello"},
        {"app", "TuxedoJS"},
        {"protocol", (long long)PROTOCOL},
        {"spec", "tuxedo-ui/1"},
        {"engine", std::string("TuxedoJS/") + kVersion},
        {"replyFormat", "json"},
        {"languages", JsonArray{JsonValue(std::string("tuxjson"))}},
        {"viewport", viewportJson(vp, true)}
    };
    return Json::write(o) + "\n";
}

std::string Responses::click(const std::string& screenId, const std::string& buttonId,
                             const JsonValue& values, const Viewport& vp, const std::string& t) {
    JsonObjectOrdered o;
    o.items = {{"event","click"},{"screen",screenId},{"button",buttonId},{"widget",buttonId},{"values",values}};
    addCommon(o, vp, t);
    return Json::write(o) + "\n";
}

std::string Responses::change(const std::string& screenId, const std::string& widgetId,
                              const JsonValue& value, const JsonValue& values,
                              const Viewport& vp, const std::string& t) {
    JsonObjectOrdered o;
    o.items = {{"event","change"},{"screen",screenId},{"widget",widgetId},
               {"value",value},{"values",values}};
    addCommon(o, vp, t);
    return Json::write(o) + "\n";
}

std::string Responses::custom(const std::string& screenId, const std::string& widgetId,
                              const std::string& name, const JsonValue& data,
                              const JsonValue& values, const Viewport& vp, const std::string& t) {
    JsonObjectOrdered o;
    o.items = {{"event","custom"},{"screen",screenId},{"widget",widgetId},
               {"name",name},{"data",data},{"values",values}};
    addCommon(o, vp, t);
    return Json::write(o) + "\n";
}

std::string Responses::mount(const std::string& screenId, const JsonValue& values,
                             const Viewport& vp, const std::string& t) {
    JsonObjectOrdered o;
    o.items = {{"event","mount"},{"screen",screenId},{"values",values}};
    addCommon(o, vp, t);
    return Json::write(o) + "\n";
}

std::string Responses::unmount(const std::string& screenId, const JsonValue& values,
                               const Viewport& vp, const std::string& t) {
    JsonObjectOrdered o;
    o.items = {{"event","unmount"},{"screen",screenId},{"values",values}};
    addCommon(o, vp, t);
    return Json::write(o) + "\n";
}

std::string Responses::resize(const std::string& breakpoint, const JsonValue& values,
                              const Viewport& vp, const std::string& t) {
    JsonObjectOrdered o;
    o.items = {{"event","resize"},{"breakpoint",breakpoint},{"values",values}};
    addCommon(o, vp, t);
    return Json::write(o) + "\n";
}

std::string Responses::error(const std::string& screenId, const std::string& message,
                             const JsonValue& values, const Viewport& vp, const std::string& t) {
    JsonObjectOrdered o;
    o.items = {{"event","error"},{"screen",screenId},{"message",message},{"values",values}};
    addCommon(o, vp, t);
    return Json::write(o) + "\n";
}

std::string Responses::script(const JsonValue& data, const Viewport& vp, const std::string& t) {
    JsonObjectOrdered o;
    o.items = {{"event","script"},{"data",data}};
    addCommon(o, vp, t);
    return Json::write(o) + "\n";
}

std::string Responses::valueKey(const std::string& screenId, const std::string& widgetId) { return screenId + "/" + widgetId; }

static void collectValuesFrom(const std::vector<WidgetPtr>& widgets, const std::string& screenId,
                              const std::map<std::string,std::string>& stored, JsonObjectOrdered& out) {
    for (const auto& w : widgets) {
        if (auto i = std::dynamic_pointer_cast<InputW>(w)) {
            if (!i->id.empty()) {
                auto it = stored.find(Responses::valueKey(screenId, i->id));
                out.items.push_back({i->id, it != stored.end() ? JsonValue(it->second) : JsonValue(i->defaultValue)});
            }
        } else if (auto s = std::dynamic_pointer_cast<SelectW>(w)) {
            if (!s->id.empty()) {
                auto it = stored.find(Responses::valueKey(screenId, s->id));
                out.items.push_back({s->id, it != stored.end() ? JsonValue(it->second) : JsonValue(s->effectiveDefault())});
            }
        } else if (auto c = std::dynamic_pointer_cast<CheckboxW>(w)) {
            if (!c->id.empty()) {
                auto it = stored.find(Responses::valueKey(screenId, c->id));
                bool val = it != stored.end() ? (it->second == "true") : c->defaultValue;
                out.items.push_back({c->id, val});
            }
        } else if (auto c = std::dynamic_pointer_cast<ContainerW>(w)) {
            collectValuesFrom(c->children, screenId, stored, out);
        }
    }
}

JsonValue Responses::collectValues(const Screen& screen, const std::map<std::string,std::string>& stored) {
    JsonObjectOrdered out;
    collectValuesFrom(screen.widgets, screen.id, stored, out);
    return JsonValue(out);
}

} // namespace sm




