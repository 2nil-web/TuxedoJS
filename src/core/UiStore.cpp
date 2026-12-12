#include "core/UiStore.h"
#include "core/Interpolation.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <sstream>

namespace sm {

namespace {
std::string toLower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
} // namespace

UiStore::UiStore(bool json5) : json5_(json5) {}

void UiStore::log(const std::string& level, const std::string& message) {
    if (runner_) runner_->log(level, message);
    else std::fprintf(stderr, "[%s] %s\n", level.c_str(), message.c_str());
}

void UiStore::script(const std::string& data) {
    if (runner_) runner_->script(data);
}

Screen* UiStore::findMut(const std::string& id) {
    auto it = screens_.find(id);
    return it == screens_.end() ? nullptr : &it->second;
}

const Screen* UiStore::find(const std::string& id) const {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = screens_.find(id);
    return it == screens_.end() ? nullptr : &it->second;
}

JsonObjectOrdered* UiStore::state(const std::string& id) {
    std::lock_guard<std::mutex> lk(mtx_);
    Screen* s = findMut(id);
    return s ? &s->state : nullptr;
}

void UiStore::mergeState(const std::string& id, const JsonObjectOrdered& state) {
    std::lock_guard<std::mutex> lk(mtx_);
    Screen* s = findMut(id);
    if (!s) return;
    for (const auto& kv : state.items) s->state.set(kv.first, kv.second);
    s->document.set("state", JsonValue(s->state));
    dirty_ = true;
    version_++;
}

void UiStore::putScreen(Screen screen, bool isNew) {
    const std::string id = screen.id;
    screens_[id] = std::move(screen);
    if (isNew) order_.push_back(id);
}

void UiStore::removeScreen(const std::string& id) {
    screens_.erase(id);
    order_.erase(std::remove(order_.begin(), order_.end(), id), order_.end());
}

void UiStore::clearValues(const std::string& id) {
    const std::string prefix = id + "/";
    for (auto it = values_.begin(); it != values_.end();) {
        if (it->first.compare(0, prefix.size(), prefix) == 0) it = values_.erase(it);
        else ++it;
    }
}

JsonValue UiStore::screenValues(const Screen& screen) const {
    return Responses::collectValues(screen, values_);
}

bool UiStore::applyJson(const std::string& text, bool json5, std::string& error) {
    try {
        JsonValue root = Json::parse(text, json5);
        if (!root.isObject()) {
            error = "the document must be a JSON object";
            return false;
        }
        return apply(*root.asObject(), error);
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

bool UiStore::apply(const JsonObjectOrdered& document, std::string& error) {
    std::string screenId;
    bool mount = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        screenId = Fields::str(document, "id", "main");
        if (screenId.empty()) screenId = "main";
        std::string mode = toLower(Fields::str(document, "mode", "replace"));
        const bool reset = Fields::boolean(document, "reset", false);

        if (mode == "clear") {
            // Unmount is dispatched outside the lock.
            mount = false;
        } else {
            if (!document.has("widgets") && !document.has("type")) return true;

            Screen* old = findMut(screenId);
            std::vector<JsonValue> docs = WidgetParser::documentsOf(document);
            std::vector<JsonValue> mergedDocs;
            if (mode == "append" && old) {
                mergedDocs = old->widgetDocs;
                mergedDocs.insert(mergedDocs.end(), docs.begin(), docs.end());
            } else if (mode == "update" && old) {
                mergedDocs = old->widgetDocs;
                for (auto& patchDoc : docs) {
                    std::string pid = patchDoc.isObject() ? Fields::str(*patchDoc.asObject(), "id") : "";
                    bool found = false;
                    if (!pid.empty()) {
                        for (auto& existing : mergedDocs) {
                            if (!existing.isObject() || Fields::str(*existing.asObject(), "id") != pid) continue;
                            JsonObjectOrdered merged = *existing.asObject();
                            if (patchDoc.isObject()) {
                                for (const auto& kv : patchDoc.asObject()->items) merged.set(kv.first, kv.second);
                            }
                            existing = JsonValue(merged);
                            found = true;
                            break;
                        }
                    }
                    if (!found) mergedDocs.push_back(patchDoc);
                }
            } else {
                mergedDocs = docs;
            }

            Screen ns;
            ns.id = screenId;
            ns.widgetDocs = mergedDocs;
            ns.widgets = WidgetParser::parseList(mergedDocs);

            // Top-level fields: keep the previous value when the patch omits them.
            JsonObjectOrdered merged = old ? old->document : JsonObjectOrdered{};
            for (const auto& kv : document.items) {
                if (kv.first == "widgets" || kv.first == "state") continue;
                merged.set(kv.first, kv.second);
            }
            merged.set("id", JsonValue(screenId));
            JsonArray widgetArray;
            for (const auto& d : mergedDocs) widgetArray.push_back(d);
            merged.set("widgets", JsonValue(widgetArray));

            // State is merged, not replaced.
            if (old) ns.state = old->state;
            if (const JsonValue* st = document.get("state"); st && st->isObject()) {
                for (const auto& kv : st->asObject()->items) ns.state.set(kv.first, kv.second);
            }
            merged.set("state", JsonValue(ns.state));
            ns.document = merged;

            if (const JsonValue* tv = document.get("title")) {
                if (!tv->isNull()) ns.title = Fields::display(*tv);
            } else if (old) ns.title = old->title;

            if (const JsonValue* iv = document.get("icon")) {
                if (iv->isString()) {
                    auto parsed = Icons::parse(*iv->asString());
                    if (parsed) ns.icon = parsed;
                    else if (old) ns.icon = old->icon;
                }
            } else if (old) ns.icon = old->icon;

            if (const JsonValue* lv = document.get("layout"); lv && lv->isObject()) ns.layout = *lv->asObject();
            else if (old) ns.layout = old->layout;

            if (const JsonValue* tv = document.get("theme"); tv && tv->isObject()) ns.theme = *tv->asObject();
            else if (old) ns.theme = old->theme;

            if (const JsonValue* ov = document.get("on"); ov && ov->isObject()) ns.on = *ov->asObject();
            else if (old) ns.on = old->on;

            if (const JsonValue* sv = document.get("scripts"); sv && sv->isObject()) ns.scripts = *sv->asObject();
            else if (old) ns.scripts = old->scripts;

            if (old) ns.tabIndex = old->tabIndex;
            const bool isNew = (old == nullptr);
            putScreen(std::move(ns), isNew);
            if (reset) clearValues(screenId);
            syncDefaults(screenId);
            // mount only on first creation; updates/appends must not remount.
            mount = isNew;
            dirty_ = true;
            version_++;
        }
    }

    if (toLower(Fields::str(document, "mode", "replace")) == "clear") {
        dispatch(screenId, "unmount", "", JsonValue(JsonNull{}));
        std::lock_guard<std::mutex> lk(mtx_);
        removeScreen(screenId);
        clearValues(screenId);
        dirty_ = true;
        version_++;
        return true;
    }
    if (mount) dispatch(screenId, "mount", "", JsonValue(JsonNull{}));
    (void)error;
    return true;
}

bool UiStore::update(const std::string& screenId, const JsonObjectOrdered& patch,
                     std::string& error, const std::string* forcedMode) {
    std::string mode = forcedMode ? *forcedMode : toLower(Fields::str(patch, "mode", "update"));
    JsonObjectOrdered doc = patch;
    doc.set("id", JsonValue(screenId));
    doc.set("mode", JsonValue(mode));
    return apply(doc, error);
}

void UiStore::render(const std::string& screenId) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (screenId.empty()) {
        for (auto& kv : screens_) kv.second.widgets = WidgetParser::parseList(kv.second.widgetDocs);
    } else if (Screen* s = findMut(screenId)) {
        s->widgets = WidgetParser::parseList(s->widgetDocs);
    }
    dirty_ = true;
    version_++;
}

void UiStore::clear(const std::string& screenId) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!findMut(screenId)) return;
    }
    dispatch(screenId, "unmount", "", JsonValue(JsonNull{}));
    std::lock_guard<std::mutex> lk(mtx_);
    removeScreen(screenId);
    clearValues(screenId);
    dirty_ = true;
    version_++;
}

void UiStore::setViewport(int width, int height) {
    int w = std::max(0, width), h = std::max(0, height);
    std::string bp = breakpointOf(w);
    std::string oldBp;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        oldBp = viewport_.breakpoint;
        changed = viewport_.width != w || viewport_.height != h || oldBp != bp;
        viewport_ = Viewport{w, h, bp};
        if (changed) { dirty_ = true; version_++; }
    }
    if (changed && oldBp != bp) {
        std::vector<std::string> ids;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            ids = order_;
        }
        for (const auto& id : ids) dispatch(id, "resize", "", JsonValue(bp));
    }
}

Viewport UiStore::viewport() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return viewport_;
}

std::vector<std::string> UiStore::screenIds() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return order_;
}

JsonValue UiStore::values(const std::string& screenId) const {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = screens_.find(screenId);
    if (it == screens_.end()) return JsonValue(JsonObjectOrdered{});
    return screenValues(it->second);
}

JsonValue UiStore::allValues() const {
    std::lock_guard<std::mutex> lk(mtx_);
    JsonObjectOrdered out;
    for (const auto& kv : values_) out.set(kv.first, JsonValue(kv.second));
    return JsonValue(out);
}

std::map<std::string, std::string> UiStore::rawValues() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return values_;
}

void UiStore::setValue(const std::string& screenId, const std::string& widgetId,
                       const std::string& value, bool commit) {
    bool checkbox = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        values_[Responses::valueKey(screenId, widgetId)] = value;
        if (Screen* s = findMut(screenId)) {
            if (const Widget* w = findWidget(*s, widgetId)) checkbox = dynamic_cast<const CheckboxW*>(w) != nullptr;
        }
        // Ne pas marquer dirty : la valeur est déjà reflétée par le widget FLTK.
        // Un rebuild complet à chaque frappe détruirait le focus. Les handlers
        // JS qui modifient l'UI appellent ctx.update()/render() qui marquent dirty.
    }
    JsonValue eventValue = checkbox ? JsonValue(value == "true" || value == "1") : JsonValue(value);
    dispatch(screenId, commit ? "change" : "input", widgetId, eventValue);
}

void UiStore::focusEvent(const std::string& screenId, const std::string& widgetId, bool focused) {
    dispatch(screenId, focused ? "focus" : "blur", widgetId, JsonValue(JsonNull{}));
}

void UiStore::submit(const std::string& screenId) {
    JsonValue values = this->values(screenId);
    dispatch(screenId, "submit", "", values);
}

void UiStore::click(const std::string& screenId, const std::string& widgetId) {
    dispatch(screenId, "click", widgetId, JsonValue(widgetId));
}

bool UiStore::consumeDirty() {
    std::lock_guard<std::mutex> lk(mtx_);
    bool d = dirty_;
    dirty_ = false;
    return d;
}

long long UiStore::version() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return version_;
}

const Widget* UiStore::findWidget(const Screen& screen, const std::string& id) {
    if (id.empty()) return nullptr;
    const Widget* found = nullptr;
    auto walk = [&](const std::vector<WidgetPtr>& widgets, auto&& self) -> void {
        for (const auto& w : widgets) {
            if (!w) continue;
            if (w->id == id) { found = w.get(); return; }
            if (auto c = std::dynamic_pointer_cast<ContainerW>(w)) {
                self(c->children, self);
                if (found) return;
            }
        }
    };
    walk(screen.widgets, walk);
    return found;
}

bool UiStore::matches(const std::string& selector, const Widget* widget, const Screen& screen) {
    std::string s = selector;
    trim(s);
    if (s.empty() || s == "*") return true;
    if (s[0] == '#') {
        std::string target = s.substr(1);
        return target == (widget ? widget->id : screen.id);
    }
    if (s[0] == '.') {
        std::string token = s.substr(1);
        if (!widget) return false;
        std::istringstream iss(widget->klass);
        std::string part;
        while (iss >> part) if (part == token) return true;
        return false;
    }
    return widget ? s == widget->type : s == screen.id;
}

void UiStore::interpolateWidget(const WidgetPtr& w, const JsonObjectOrdered& state,
                                const JsonObjectOrdered& values, const JsonObjectOrdered& event) {
    auto sub = [&](std::string& s) { s = Interpolation::substitute(s, state, values, event); };
    if (auto x = std::dynamic_pointer_cast<TextW>(w)) sub(x->text);
    else if (auto x = std::dynamic_pointer_cast<ButtonW>(w)) sub(x->label);
    else if (auto x = std::dynamic_pointer_cast<InputW>(w)) { sub(x->label); sub(x->placeholder); sub(x->defaultValue); }
    else if (auto x = std::dynamic_pointer_cast<SelectW>(w)) { sub(x->label); for (auto& o : x->options) sub(o.label); }
    else if (auto x = std::dynamic_pointer_cast<CheckboxW>(w)) sub(x->label);
    else if (auto x = std::dynamic_pointer_cast<ProgressW>(w)) { sub(x->label); sub(x->text); }
    else if (auto x = std::dynamic_pointer_cast<ImageW>(w)) sub(x->alt);
    else if (auto x = std::dynamic_pointer_cast<ContainerW>(w)) {
        sub(x->label);
        for (auto& c : x->children) interpolateWidget(c, state, values, event);
    }
}

static void filterContainerChildren(ContainerW& c, const std::string& breakpoint) {
    std::stable_sort(c.children.begin(), c.children.end(), [&](const WidgetPtr& a, const WidgetPtr& b) {
        return WidgetParser::orderAt(*a, breakpoint, 0) < WidgetParser::orderAt(*b, breakpoint, 0);
    });
    std::vector<WidgetPtr> children;
    children.reserve(c.children.size());
    for (auto& child : c.children) {
        if (!WidgetParser::visibleAt(*child, breakpoint)) continue;
        WidgetPtr copy(child->clone());
        if (auto nested = std::dynamic_pointer_cast<ContainerW>(copy)) {
            filterContainerChildren(*nested, breakpoint);
        }
        children.push_back(std::move(copy));
    }
    c.children = std::move(children);
}

Screen UiStore::renderScreen(const Screen& s, const JsonObjectOrdered& state,
                             const JsonValue& values, const std::string& breakpoint) {
    JsonObjectOrdered emptyEvent;
    Screen out = s;
    out.breakpoint = breakpoint;
    out.widgets.clear();
    std::vector<WidgetPtr> sorted = s.widgets;
    std::stable_sort(sorted.begin(), sorted.end(), [&](const WidgetPtr& a, const WidgetPtr& b) {
        return WidgetParser::orderAt(*a, breakpoint, 0) < WidgetParser::orderAt(*b, breakpoint, 0);
    });
    const JsonObjectOrdered valuesObj = values.isObject() ? *values.asObject() : JsonObjectOrdered{};
    for (auto& w : sorted) {
        if (!WidgetParser::visibleAt(*w, breakpoint)) continue;
        WidgetPtr copy(w->clone());
        if (auto c = std::dynamic_pointer_cast<ContainerW>(copy)) {
            filterContainerChildren(*c, breakpoint);
        }
        interpolateWidget(copy, state, valuesObj, emptyEvent);
        out.widgets.push_back(std::move(copy));
    }
    if (s.title) out.title = Interpolation::substitute(*s.title, state, valuesObj, emptyEvent);
    return out;
}

std::vector<Screen> UiStore::snapshot() const {
    std::lock_guard<std::mutex> lk(mtx_);
    std::vector<Screen> out;
    for (const auto& id : order_) {
        auto it = screens_.find(id);
        if (it == screens_.end()) continue;
        out.push_back(renderScreen(it->second, it->second.state, screenValues(it->second), viewport_.breakpoint));
    }
    return out;
}

void UiStore::syncDefaults(const std::string& id) {
    Screen* s = findMut(id);
    if (!s) return;
    JsonValue vals = screenValues(*s);
    for (const auto& w : WidgetParser::parseList(s->widgetDocs)) {
        std::string def;
        if (auto i = std::dynamic_pointer_cast<InputW>(w)) def = i->defaultValue;
        else if (auto sel = std::dynamic_pointer_cast<SelectW>(w)) def = sel->effectiveDefault();
        else if (auto c = std::dynamic_pointer_cast<CheckboxW>(w)) def = c->defaultValue ? "true" : "false";
        else continue;
        auto key = Responses::valueKey(id, w->id);
        if (values_.find(key) == values_.end()) {
            const JsonValue* v = vals.isObject() ? vals.asObject()->get(w->id) : nullptr;
            values_[key] = v ? Fields::display(*v).value_or(def) : def;
        }
    }
}

void UiStore::dispatch(const std::string& screenId, const std::string& type,
                       const std::string& widgetId, const JsonValue& value) {
    Screen screenCopy;
    JsonObjectOrdered valuesObj;
    std::string breakpoint;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        Screen* s = findMut(screenId);
        if (!s) return;
        screenCopy = *s;
        JsonValue vals = screenValues(*s);
        if (vals.isObject()) valuesObj = *vals.asObject();
        breakpoint = viewport_.breakpoint;
    }

    JsonObjectOrdered event;
    event.set("type", JsonValue(type));
    event.set("screen", JsonValue(screenId));
    event.set("widget", widgetId.empty() ? JsonValue(JsonNull{}) : JsonValue(widgetId));
    event.set("value", value);
    event.set("values", JsonValue(valuesObj));
    event.set("breakpoint", JsonValue(breakpoint));
    event.set("time", JsonValue(isoNow()));

    const Widget* widget = findWidget(screenCopy, widgetId);
    std::vector<Handler> levels[2];
    if (widget) levels[0] = widget->handlersFor(type);
    if (const JsonValue* v = screenCopy.on.get(type)) levels[1] = parseHandlers(*v);

    bool prevented = false;
    bool stopped = false;
    for (auto& list : levels) {
        for (auto& h : list) {
            if (!matches(h.match, widget, screenCopy)) continue;
            if (h.lang != "js") {
                if (runner_) runner_->error("unsupported language: " + h.lang);
                continue;
            }
            JsonObjectOrdered stateCopy;
            {
                std::lock_guard<std::mutex> lk(mtx_);
                if (Screen* cs = findMut(screenId)) stateCopy = cs->state;
            }
            JsonValue result = runner_ ? runner_->run(h, screenId, widgetId, event, valuesObj, stateCopy, prevented, stopped)
                                       : JsonValue(JsonNull{});
            mergeState(screenId, stateCopy);

            if (result.isBool() && !*result.asBool()) prevented = true;
            else if (result.isObject()) {
                std::string err;
                const std::string mode = "update";
                update(screenId, *result.asObject(), err, &mode);
            } else if (result.isString()) {
                if (runner_) runner_->script(*result.asString());
            }
            if (stopped) return;
        }
    }
}

JsonValue* UiStore::findWidgetDocument(JsonValue& root, const std::string& id) {
    if (!root.isObject()) return nullptr;
    auto& obj = *root.asObject();
    if (Fields::str(obj, "id") == id) return &root;
    if (const JsonValue* children = obj.get("children"); children && children->isArray()) {
        for (auto& child : const_cast<JsonArray&>(*children->asArray())) {
            if (JsonValue* found = findWidgetDocument(child, id)) return found;
        }
    }
    if (const JsonValue* widgets = obj.get("widgets"); widgets && widgets->isArray()) {
        for (auto& child : const_cast<JsonArray&>(*widgets->asArray())) {
            if (JsonValue* found = findWidgetDocument(child, id)) return found;
        }
    }
    return nullptr;
}

bool UiStore::setWidget(const std::string& screenId, const std::string& widgetId,
                        const JsonObjectOrdered& patch, std::string& error) {
    bool found = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        Screen* s = findMut(screenId);
        if (!s) {
            error = "unknown screen: " + screenId;
            return false;
        }
        for (auto& d : s->widgetDocs) {
            if (JsonValue* target = findWidgetDocument(d, widgetId)) {
                auto* targetObject = const_cast<JsonObjectOrdered*>(target->asObject());
                if (!targetObject) break;
                for (const auto& kv : patch.items) targetObject->set(kv.first, kv.second);
                found = true;
                break;
            }
        }

        if (found) {
            // Widget found (possibly nested): re-apply full docs to avoid
            // mergeDocs treating a nested widget as a new top-level widget.
            JsonArray all;
            all.reserve(s->widgetDocs.size());
            for (const auto& doc : s->widgetDocs) all.push_back(doc);
            JsonObjectOrdered wrapper;
            wrapper.set("mode", JsonValue("replace"));
            wrapper.set("widgets", JsonValue(all));
            const std::string mode = "replace";
            // update() takes the lock; release first.
            // (We copied docs, so unlock before calling.)
            // Can't unlock std::lock_guard manually; restructure below.
            // Fall through by storing result in local state.
            // NOTE: handled after scope.
        } else {
            // Not found: append as top-level widget via normal merge.
            JsonObjectOrdered doc = patch;
            doc.set("id", JsonValue(widgetId));
            JsonArray one;
            one.push_back(JsonValue(doc));
            JsonObjectOrdered wrapper;
            wrapper.set("mode", JsonValue("update"));
            wrapper.set("widgets", JsonValue(one));
            const std::string mode = "update";
            return update(screenId, wrapper, error, &mode);
        }
    }

    // Found path: rebuild from mutated docs (lock released).
    JsonArray all;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        Screen* s = findMut(screenId);
        if (!s) { error = "unknown screen: " + screenId; return false; }
        all.reserve(s->widgetDocs.size());
        for (const auto& doc : s->widgetDocs) all.push_back(doc);
    }
    JsonObjectOrdered wrapper;
    wrapper.set("mode", JsonValue("replace"));
    wrapper.set("widgets", JsonValue(all));
    const std::string mode = "replace";
    return update(screenId, wrapper, error, &mode);
}

} // namespace sm





