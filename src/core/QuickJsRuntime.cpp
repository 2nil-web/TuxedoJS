#include "core/QuickJsRuntime.h"
#include "core/Json.h"
#include "core/Widgets.h"

#include <quickjs/quickjs.h>

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace sm {

namespace {

long long steadyNowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

std::string toCString(JSContext* ctx, JSValueConst value) {
    const char* ptr = JS_ToCString(ctx, value);
    if (!ptr) return std::string();
    std::string out(ptr);
    JS_FreeCString(ctx, ptr);
    return out;
}

JsonValue errorPayload(const std::string& message, const std::string& phase) {
    JsonObjectOrdered obj;
    obj.set("message", JsonValue(message));
    obj.set("phase", JsonValue(phase));
    return JsonValue(std::move(obj));
}

// Convertit une valeur JavaScript en valeur JSON du protocole TuxedoUI.
// Les valeurs non sÃ©rialisables (fonctions, symboles, undefined) deviennent
// null, conformÃ©ment au document docs/JS-API.fr.md Â§7.
JsonValue jsToJson(JSContext* ctx, JSValueConst value, std::string& error, int depth = 0) {
    if (depth > 64) {
        error = "object nesting too deep";
        return JsonValue(JsonNull{});
    }
    if (JS_IsUndefined(value) || JS_IsNull(value)) return JsonValue(JsonNull{});
    if (JS_IsBool(value)) return JsonValue(JS_ToBool(ctx, value) != 0);
    if (JS_IsNumber(value)) {
        double d = 0.0;
        if (JS_ToFloat64(ctx, &d, value) < 0) {
            error = "number conversion failed";
            return JsonValue(JsonNull{});
        }
        if (d >= static_cast<double>(LLONG_MIN) && d <= static_cast<double>(LLONG_MAX) &&
            d == static_cast<double>(static_cast<long long>(d))) {
            return JsonValue(static_cast<long long>(d));
        }
        return JsonValue(d);
    }
    if (JS_IsString(value)) {
        size_t len = 0;
        const char* ptr = JS_ToCStringLen(ctx, &len, value);
        if (!ptr) {
            error = "string conversion failed";
            return JsonValue(JsonNull{});
        }
        std::string out(ptr, len);
        JS_FreeCString(ctx, ptr);
        return JsonValue(std::move(out));
    }
    if (JS_IsArray(ctx, value)) {
        JsonArray array;
        JSValue lengthValue = JS_GetPropertyStr(ctx, value, "length");
        uint32_t length = 0;
        if (JS_ToUint32(ctx, &length, lengthValue) < 0) length = 0;
        JS_FreeValue(ctx, lengthValue);
        array.reserve(length);
        for (uint32_t i = 0; i < length; ++i) {
            JSValue item = JS_GetPropertyUint32(ctx, value, i);
            array.push_back(jsToJson(ctx, item, error, depth + 1));
            JS_FreeValue(ctx, item);
        }
        return JsonValue(std::move(array));
    }
    if (JS_IsObject(value)) {
        JsonObjectOrdered object;
        JSPropertyEnum* props = nullptr;
        uint32_t length = 0;
        if (JS_GetOwnPropertyNames(ctx, &props, &length, value,
                                    JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0) {
            error = "cannot enumerate object";
            return JsonValue(JsonNull{});
        }
        for (uint32_t i = 0; i < length; ++i) {
            const char* key = JS_AtomToCString(ctx, props[i].atom);
            if (!key) continue;
            JSValue item = JS_GetPropertyStr(ctx, value, key);
            object.set(key, jsToJson(ctx, item, error, depth + 1));
            JS_FreeValue(ctx, item);
            JS_FreeCString(ctx, key);
        }
        JS_FreePropertyEnum(ctx, props, length);
        return JsonValue(std::move(object));
    }
    return JsonValue(JsonNull{});
}

// Convertit une valeur JSON du protocole en valeur JavaScript.
JSValue jsonToJs(JSContext* ctx, const JsonValue& value) {
    if (value.isNull()) return JS_NULL;
    if (const bool* b = value.asBool()) return JS_NewBool(ctx, *b ? 1 : 0);
    if (const long long* i = value.asInt()) return JS_NewInt64(ctx, *i);
    if (value.isNumber()) return JS_NewFloat64(ctx, value.asNumber());
    if (const std::string* s = value.asString()) return JS_NewStringLen(ctx, s->data(), s->size());
    if (const JsonArray* a = value.asArray()) {
        JSValue array = JS_NewArray(ctx);
        for (size_t i = 0; i < a->size(); ++i) {
            JS_SetPropertyUint32(ctx, array, static_cast<uint32_t>(i), jsonToJs(ctx, (*a)[i]));
        }
        return array;
    }
    if (const JsonObjectOrdered* o = value.asObject()) {
        JSValue object = JS_NewObject(ctx);
        for (const auto& kv : o->items) {
            JS_SetPropertyStr(ctx, object, kv.first.c_str(), jsonToJs(ctx, kv.second));
        }
        return object;
    }
    return JS_NULL;
}

std::string osName() {
#if defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#else
    return "linux";
#endif
}

std::string archName() {
#if defined(__aarch64__) || defined(_M_ARM64)
    return "arm64";
#elif defined(__x86_64__) || defined(_M_X64)
    return "x86_64";
#elif defined(__i386__) || defined(_M_IX86)
    return "x86";
#else
    return "unknown";
#endif
}

int interruptHandler(JSRuntime*, void*) {
    // Le budget est vÃ©rifiÃ© par pump(); on ne coupe pas ici.
    return 0;
}

} // namespace

// ---------------------------------------------------------------------------
// ImplÃ©mentation interne (QuickJS confinÃ© Ã  cette unitÃ© de compilation)
// ---------------------------------------------------------------------------

struct QuickJsRuntime::Impl {
    struct Timer {
        int id = 0;
        JSValue fn{};
        long long due = 0;
        long long interval = 0;
        bool repeating = false;
        bool used = false;
    };

    QuickJsRuntime* owner = nullptr;
    UiStore& store;

    JSRuntime* rt = nullptr;
    JSContext* ctx = nullptr;
    bool initialized = false;
    bool apiInstalled = false;
    bool exitRequested = false;
    int exitCode = 0;

    int viewportWidth = 0;
    int viewportHeight = 0;
    std::string viewportBreakpoint = "xs";

    bool preventedFlag = false;
    bool stoppedFlag = false;
    std::string currentScreen;
    std::string currentWidget;

    std::vector<Timer> timers;
    int nextTimerId = 1;
    std::map<std::string, std::vector<JSValue>> listeners;
    std::vector<std::string> permissions;

    Impl(QuickJsRuntime* o, UiStore& s) : owner(o), store(s) {}
    ~Impl() { shutdown(); }

    void shutdown();
    bool init(std::string& error);
    bool reset(std::string& error);
    bool installApi(std::string& error);
    bool eval(const std::string& source, const std::string& filename,
              bool callMain, std::string& error);
    void pump();
    void setViewport(int width, int height);
    void updatePlatform();
    void fireTimers();
    void dispatchEvent(const std::string& name, const JsonValue& data);
    void emitNamed(const std::string& name, const JsonValue& data);
    void sendText(const std::string& text, bool newline);
    std::string takeException();
    void parsePermissions(const std::string& source);
    bool hasPermission(const std::string& permission) const;

    JSValue addTimer(const JSValueConst* argv, int argc, bool repeating);
    JSValue clearTimer(const JSValueConst* argv, int argc);

    JsonValue run(const Handler& handler,
                  const std::string& screenId,
                  const std::string& widgetId,
                  const JsonObjectOrdered& event,
                  const JsonObjectOrdered& values,
                  JsonObjectOrdered& state,
                  bool& prevented,
                  bool& stopped);
};

// ---------------------------------------------------------------------------
// API JavaScript (tux.* et ctx.*)
// ---------------------------------------------------------------------------

struct QuickJsApi {
    static QuickJsRuntime::Impl* impl(JSContext* ctx) {
        auto* owner = static_cast<QuickJsRuntime*>(JS_GetContextOpaque(ctx));
        return owner ? owner->impl_.get() : nullptr;
    }

    // tux.*
    static JSValue tuxLog(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxExit(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxRender(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxUpdate(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxSetWidget(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxRenderScreen(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxClear(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxScreens(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxValues(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxOn(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxOff(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxEmit(JSContext*, JSValueConst, int, JSValueConst*);

    static JSValue setTimeout(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue clearTimeout(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue setInterval(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue clearInterval(JSContext*, JSValueConst, int, JSValueConst*);

    static JSValue sshProfiles(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue sshProfile(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue sshConnect(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue sshAttach(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue sshDetach(JSContext*, JSValueConst, int, JSValueConst*);

    // ctx.*
    static JSValue ctxSetWidget(JSContext*, JSValueConst, int, JSValueConst*, int, JSValue*);
    static JSValue ctxUpdate(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue ctxRender(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue ctxEmit(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue ctxSend(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue ctxLog(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue ctxPreventDefault(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue ctxStopPropagation(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue ctxExit(JSContext*, JSValueConst, int, JSValueConst*);
};

// ---------------------------------------------------------------------------
// Impl:: lifecycle
// ---------------------------------------------------------------------------

void QuickJsRuntime::Impl::shutdown() {
    if (ctx) {
        for (auto& kv : listeners) {
            for (JSValue fn : kv.second) JS_FreeValue(ctx, fn);
        }
        listeners.clear();
        for (auto& timer : timers) {
            if (timer.used) JS_FreeValue(ctx, timer.fn);
        }
        timers.clear();
        JS_SetContextOpaque(ctx, nullptr);
        JS_FreeContext(ctx);
        ctx = nullptr;
    }
    if (rt) {
        JS_FreeRuntime(rt);
        rt = nullptr;
    }
    initialized = false;
    apiInstalled = false;
}

bool QuickJsRuntime::Impl::init(std::string& error) {
    if (initialized) return true;

    rt = JS_NewRuntime();
    if (!rt) {
        error = "cannot create QuickJS runtime";
        return false;
    }
    JS_SetRuntimeInfo(rt, "TuxedoJS");
    JS_SetMemoryLimit(rt, 64u * 1024u * 1024u);
    JS_SetMaxStackSize(rt, 4u * 1024u * 1024u);

    ctx = JS_NewContext(rt);
    if (!ctx) {
        error = "cannot create QuickJS context";
        JS_FreeRuntime(rt);
        rt = nullptr;
        return false;
    }
    JS_SetContextOpaque(ctx, owner);
    JS_SetInterruptHandler(rt, &interruptHandler, this);

    if (!installApi(error)) return false;
    updatePlatform();

    initialized = true;
    return true;
}

bool QuickJsRuntime::Impl::reset(std::string& error) {
    if (!rt) return init(error);

    // Libère timers/listeners liés à l'ancien contexte.
    for (auto& t : timers) {
        if (t.used) JS_FreeValue(ctx, t.fn);
    }
    timers.clear();
    for (auto& kv : listeners) {
        for (auto& fn : kv.second) JS_FreeValue(ctx, fn);
    }
    listeners.clear();
    permissions.clear();
    preventedFlag = false;
    stoppedFlag = false;
    exitRequested = false;
    exitCode = 0;
    apiInstalled = false;

    if (ctx) {
        JS_FreeContext(ctx);
        ctx = nullptr;
    }

    ctx = JS_NewContext(rt);
    if (!ctx) {
        error = "cannot create QuickJS context";
        return false;
    }
    JS_SetContextOpaque(ctx, owner);
    JS_SetInterruptHandler(rt, &interruptHandler, this);
    if (!installApi(error)) return false;
    updatePlatform();
    initialized = true;
    return true;
}

bool QuickJsRuntime::Impl::installApi(std::string& error) {
    if (!ctx) {
        error = "JS context not initialized";
        return false;
    }
    if (apiInstalled) return true;

    JSValue global = JS_GetGlobalObject(ctx);
    JSValue tux = JS_NewObject(ctx);

    JS_SetPropertyStr(ctx, tux, "version", JS_NewString(ctx, "1.0"));

    JSValue platform = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, platform, "name", JS_NewString(ctx, "pc"));
    JS_SetPropertyStr(ctx, platform, "os", JS_NewString(ctx, osName().c_str()));
    JS_SetPropertyStr(ctx, platform, "arch", JS_NewString(ctx, archName().c_str()));
    JS_SetPropertyStr(ctx, platform, "width", JS_NewInt32(ctx, 0));
    JS_SetPropertyStr(ctx, platform, "height", JS_NewInt32(ctx, 0));
    JS_SetPropertyStr(ctx, platform, "breakpoint", JS_NewString(ctx, "xs"));
    JS_SetPropertyStr(ctx, platform, "density", JS_NewString(ctx, "normal"));
    JS_SetPropertyStr(ctx, tux, "platform", platform);

    JS_SetPropertyStr(ctx, tux, "argv", JS_NewArray(ctx));

    JS_SetPropertyStr(ctx, tux, "log", JS_NewCFunction(ctx, &QuickJsApi::tuxLog, "log", 2));
    JS_SetPropertyStr(ctx, tux, "exit", JS_NewCFunction(ctx, &QuickJsApi::tuxExit, "exit", 1));
    JS_SetPropertyStr(ctx, tux, "render", JS_NewCFunction(ctx, &QuickJsApi::tuxRender, "render", 2));
    JS_SetPropertyStr(ctx, tux, "update", JS_NewCFunction(ctx, &QuickJsApi::tuxUpdate, "update", 2));
    JS_SetPropertyStr(ctx, tux, "setWidget", JS_NewCFunction(ctx, &QuickJsApi::tuxSetWidget, "setWidget", 3));
    JS_SetPropertyStr(ctx, tux, "renderScreen", JS_NewCFunction(ctx, &QuickJsApi::tuxRenderScreen, "renderScreen", 1));
    JS_SetPropertyStr(ctx, tux, "clear", JS_NewCFunction(ctx, &QuickJsApi::tuxClear, "clear", 1));
    JS_SetPropertyStr(ctx, tux, "screens", JS_NewCFunction(ctx, &QuickJsApi::tuxScreens, "screens", 0));
    JS_SetPropertyStr(ctx, tux, "values", JS_NewCFunction(ctx, &QuickJsApi::tuxValues, "values", 1));
    JS_SetPropertyStr(ctx, tux, "on", JS_NewCFunction(ctx, &QuickJsApi::tuxOn, "on", 2));
    JS_SetPropertyStr(ctx, tux, "off", JS_NewCFunction(ctx, &QuickJsApi::tuxOff, "off", 2));
    JS_SetPropertyStr(ctx, tux, "emit", JS_NewCFunction(ctx, &QuickJsApi::tuxEmit, "emit", 2));

    JS_SetPropertyStr(ctx, tux, "setTimeout", JS_NewCFunction(ctx, &QuickJsApi::setTimeout, "setTimeout", 2));
    JS_SetPropertyStr(ctx, tux, "clearTimeout", JS_NewCFunction(ctx, &QuickJsApi::clearTimeout, "clearTimeout", 1));
    JS_SetPropertyStr(ctx, tux, "setInterval", JS_NewCFunction(ctx, &QuickJsApi::setInterval, "setInterval", 2));
    JS_SetPropertyStr(ctx, tux, "clearInterval", JS_NewCFunction(ctx, &QuickJsApi::clearInterval, "clearInterval", 1));

    JSValue ui = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, ui, "render", JS_NewCFunction(ctx, &QuickJsApi::tuxRender, "render", 2));
    JS_SetPropertyStr(ctx, ui, "update", JS_NewCFunction(ctx, &QuickJsApi::tuxUpdate, "update", 2));
    JS_SetPropertyStr(ctx, ui, "setWidget", JS_NewCFunction(ctx, &QuickJsApi::tuxSetWidget, "setWidget", 3));
    JS_SetPropertyStr(ctx, ui, "renderScreen", JS_NewCFunction(ctx, &QuickJsApi::tuxRenderScreen, "renderScreen", 1));
    JS_SetPropertyStr(ctx, ui, "clear", JS_NewCFunction(ctx, &QuickJsApi::tuxClear, "clear", 1));
    JS_SetPropertyStr(ctx, ui, "screens", JS_NewCFunction(ctx, &QuickJsApi::tuxScreens, "screens", 0));
    JS_SetPropertyStr(ctx, ui, "values", JS_NewCFunction(ctx, &QuickJsApi::tuxValues, "values", 1));
    JS_SetPropertyStr(ctx, tux, "ui", ui);

    JSValue ssh = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, ssh, "profiles", JS_NewCFunction(ctx, &QuickJsApi::sshProfiles, "profiles", 0));
    JS_SetPropertyStr(ctx, ssh, "profile", JS_NewCFunction(ctx, &QuickJsApi::sshProfile, "profile", 1));
    JS_SetPropertyStr(ctx, ssh, "connect", JS_NewCFunction(ctx, &QuickJsApi::sshConnect, "connect", 2));
    JS_SetPropertyStr(ctx, ssh, "attach", JS_NewCFunction(ctx, &QuickJsApi::sshAttach, "attach", 1));
    JS_SetPropertyStr(ctx, ssh, "detach", JS_NewCFunction(ctx, &QuickJsApi::sshDetach, "detach", 0));
    JS_SetPropertyStr(ctx, tux, "ssh", ssh);

    JS_SetPropertyStr(ctx, global, "tux", tux);
    JS_FreeValue(ctx, global);

    apiInstalled = true;
    return true;
}

void QuickJsRuntime::Impl::updatePlatform() {
    if (!ctx) return;
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue tux = JS_GetPropertyStr(ctx, global, "tux");
    JSValue platform = JS_GetPropertyStr(ctx, tux, "platform");
    if (JS_IsObject(platform)) {
        JS_SetPropertyStr(ctx, platform, "name", JS_NewString(ctx, "pc"));
        JS_SetPropertyStr(ctx, platform, "os", JS_NewString(ctx, osName().c_str()));
        JS_SetPropertyStr(ctx, platform, "arch", JS_NewString(ctx, archName().c_str()));
        JS_SetPropertyStr(ctx, platform, "width", JS_NewInt32(ctx, viewportWidth));
        JS_SetPropertyStr(ctx, platform, "height", JS_NewInt32(ctx, viewportHeight));
        JS_SetPropertyStr(ctx, platform, "breakpoint",
                            JS_NewString(ctx, viewportBreakpoint.c_str()));
        JS_SetPropertyStr(ctx, platform, "density", JS_NewString(ctx, "normal"));
    }
    JS_FreeValue(ctx, platform);
    JS_FreeValue(ctx, tux);
    JS_FreeValue(ctx, global);
}

void QuickJsRuntime::Impl::setViewport(int width, int height) {
    viewportWidth = std::max(0, width);
    viewportHeight = std::max(0, height);
    viewportBreakpoint = breakpointOf(viewportWidth);
    store.setViewport(viewportWidth, viewportHeight);
    updatePlatform();
}

// ---------------------------------------------------------------------------
// Impl:: evaluation, permissions, erreurs
// ---------------------------------------------------------------------------

void QuickJsRuntime::Impl::parsePermissions(const std::string& source) {
    permissions.clear();
    std::istringstream in(source);
    std::string line;
    int scanned = 0;
    while (std::getline(in, line) && scanned < 8) {
        ++scanned;
        const std::string marker = "tuxedo:permissions";
        auto markerPos = line.find(marker);
        if (markerPos == std::string::npos) continue;
        auto left = line.find('[', markerPos);
        auto right = line.rfind(']');
        if (left == std::string::npos || right == std::string::npos || right <= left) continue;
        try {
            JsonValue parsed = Json::parse(line.substr(left, right - left + 1), false);
            if (parsed.isArray()) {
                for (const auto& item : *parsed.asArray()) {
                    if (item.isString()) permissions.push_back(*item.asString());
                }
            }
        } catch (const std::exception&) {
            // En-tÃªte illisible : on conserve les permissions implicites.
        }
        break;
    }
}

bool QuickJsRuntime::Impl::hasPermission(const std::string& permission) const {
    if (permission == "ui") return true;
    return std::find(permissions.begin(), permissions.end(), permission) != permissions.end();
}

std::string QuickJsRuntime::Impl::takeException() {
    std::string out;
    if (!ctx) return "JavaScript error";
    JSValue exception = JS_GetException(ctx);

    if (JS_IsObject(exception)) {
        JSValue name = JS_GetPropertyStr(ctx, exception, "name");
        JSValue message = JS_GetPropertyStr(ctx, exception, "message");
        JSValue stack = JS_GetPropertyStr(ctx, exception, "stack");
        const std::string n = JS_IsString(name) ? toCString(ctx, name) : std::string();
        const std::string m = JS_IsString(message) ? toCString(ctx, message) : std::string();
        const std::string s = JS_IsString(stack) ? toCString(ctx, stack) : std::string();
        JS_FreeValue(ctx, name);
        JS_FreeValue(ctx, message);
        JS_FreeValue(ctx, stack);

        if (!n.empty() || !m.empty()) {
            out = (n.empty() ? std::string("Error") : n) + ": " + m;
        }
        if (!s.empty()) out += "\n" + s;
        if (out.empty()) out = toCString(ctx, exception);
    } else if (!JS_IsUndefined(exception) && !JS_IsNull(exception)) {
        out = toCString(ctx, exception);
    }

    JS_FreeValue(ctx, exception);
    if (out.empty()) out = "JavaScript error";
    return out;
}

bool QuickJsRuntime::Impl::eval(const std::string& source, const std::string& filename,
                                bool callMain, std::string& error) {
    if (!ctx) {
        error = "JS context not initialized";
        return false;
    }

    parsePermissions(source);

    JSValue value = JS_Eval(ctx, source.c_str(), source.size(), filename.c_str(),
                            JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(value)) {
        error = takeException();
        JS_FreeValue(ctx, value);
        return false;
    }
    JS_FreeValue(ctx, value);

    if (callMain) {
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue mainFn = JS_GetPropertyStr(ctx, global, "main");
        JS_FreeValue(ctx, global);
        if (JS_IsFunction(ctx, mainFn)) {
            JSValue result = JS_Call(ctx, mainFn, JS_UNDEFINED, 0, nullptr);
            if (JS_IsException(result)) {
                error = takeException();
                JS_FreeValue(ctx, result);
                JS_FreeValue(ctx, mainFn);
                return false;
            }
            JS_FreeValue(ctx, result);
        }
        JS_FreeValue(ctx, mainFn);
    }

    // DÃ©marre les Ã©ventuelles continuations asynchrones (main async, etc.).
    JSContext* jobCtx = nullptr;
    int status;
    while ((status = JS_ExecutePendingJob(rt, &jobCtx)) != 0) {
        if (status < 0) {
            std::string message = jobCtx ? toCString(jobCtx, JS_GetException(jobCtx))
                                         : std::string("promise rejection");
            owner->log("error", "promise: " + message);
        }
    }
    return true;
}

void QuickJsRuntime::Impl::pump() {
    if (!ctx) return;

    JSContext* jobCtx = nullptr;
    int status;
    while ((status = JS_ExecutePendingJob(rt, &jobCtx)) != 0) {
        if (status < 0) {
            std::string message = jobCtx ? toCString(jobCtx, JS_GetException(jobCtx))
                                         : std::string("promise rejection");
            owner->log("error", "promise: " + message);
        }
    }

    fireTimers();

    jobCtx = nullptr;
    while ((status = JS_ExecutePendingJob(rt, &jobCtx)) != 0) {
        if (status < 0) {
            std::string message = jobCtx ? toCString(jobCtx, JS_GetException(jobCtx))
                                         : std::string("promise rejection");
            owner->log("error", "promise: " + message);
        }
    }
}

// ---------------------------------------------------------------------------
// Impl:: timers et Ã©vÃ©nements
// ---------------------------------------------------------------------------

JSValue QuickJsRuntime::Impl::addTimer(const JSValueConst* argv, int argc, bool repeating) {
    if (argc < 2 || !JS_IsFunction(ctx, argv[0])) {
        return JS_ThrowTypeError(ctx, "%s expects a function and a delay",
                                 repeating ? "setInterval" : "setTimeout");
    }
    int64_t delay = 0;
    if (JS_ToInt64(ctx, &delay, argv[1]) < 0) delay = 0;
    if (delay < 0) delay = 0;

    Timer timer;
    timer.id = nextTimerId++;
    timer.fn = JS_DupValue(ctx, argv[0]);
    timer.due = steadyNowMs() + delay;
    timer.interval = delay;
    timer.repeating = repeating;
    timer.used = true;

    for (auto& slot : timers) {
        if (!slot.used) {
            slot = timer;
            return JS_NewInt32(ctx, timer.id);
        }
    }
    timers.push_back(timer);
    return JS_NewInt32(ctx, timer.id);
}

JSValue QuickJsRuntime::Impl::clearTimer(const JSValueConst* argv, int argc) {
    if (argc < 1) return JS_UNDEFINED;
    int64_t id = 0;
    if (JS_ToInt64(ctx, &id, argv[0]) < 0) return JS_UNDEFINED;
    for (auto& timer : timers) {
        if (timer.used && timer.id == static_cast<int>(id)) {
            JS_FreeValue(ctx, timer.fn);
            timer.used = false;
            break;
        }
    }
    return JS_UNDEFINED;
}

void QuickJsRuntime::Impl::fireTimers() {
    if (!ctx) return;

    std::vector<int> due;
    const long long now = steadyNowMs();
    for (const auto& timer : timers) {
        if (timer.used && timer.due <= now) due.push_back(timer.id);
    }

    for (int id : due) {
        auto findTimer = [&]() {
            return std::find_if(timers.begin(), timers.end(), [id](const Timer& t) {
                return t.used && t.id == id;
            });
        };

        auto it = findTimer();
        if (it == timers.end()) continue;

        JSValue fn = JS_DupValue(ctx, it->fn);
        const bool repeating = it->repeating;
        const long long interval = it->interval;

        JSValue result = JS_Call(ctx, fn, JS_UNDEFINED, 0, nullptr);
        JS_FreeValue(ctx, fn);
        if (JS_IsException(result)) {
            const std::string message = takeException();
            owner->log("error", "timer: " + message);
            dispatchEvent("error", errorPayload(message, "timer"));
        }
        JS_FreeValue(ctx, result);

        it = findTimer();
        if (it == timers.end()) continue;
        if (repeating) {
            it->due = steadyNowMs() + std::max<long long>(1, interval);
        } else {
            JS_FreeValue(ctx, it->fn);
            it->used = false;
        }
    }
}

void QuickJsRuntime::Impl::dispatchEvent(const std::string& name, const JsonValue& data) {
    if (!ctx) return;

    auto found = listeners.find(name);
    if (found != listeners.end() && !found->second.empty()) {
        std::vector<JSValue> callbacks;
        callbacks.reserve(found->second.size());
        for (JSValue fn : found->second) callbacks.push_back(JS_DupValue(ctx, fn));

        JSValue argument = jsonToJs(ctx, data);
        for (JSValue fn : callbacks) {
            JSValue result = JS_Call(ctx, fn, JS_UNDEFINED, 1, &argument);
            if (JS_IsException(result)) {
                owner->log("error", "listener '" + name + "': " + takeException());
            }
            JS_FreeValue(ctx, result);
            JS_FreeValue(ctx, fn);
        }
        JS_FreeValue(ctx, argument);
    }

    if (name == "error" && owner->onError) {
        std::string text = "error";
        if (data.isObject()) {
            if (const JsonValue* message = data.asObject()->get("message"); message && message->isString()) {
                text = *message->asString();
            }
        } else if (data.isString()) {
            text = *data.asString();
        }
        owner->onError(text);
    }
}

void QuickJsRuntime::Impl::emitNamed(const std::string& name, const JsonValue& data) {
    dispatchEvent(name, data);
    if (name != "custom") {
        JsonObjectOrdered payload;
        payload.set("name", JsonValue(name));
        payload.set("data", data);
        dispatchEvent("custom", JsonValue(std::move(payload)));
    }
}

void QuickJsRuntime::Impl::sendText(const std::string& text, bool newline) {
    JsonObjectOrdered payload;
    payload.set("text", JsonValue(text));
    payload.set("newline", JsonValue(newline));
    dispatchEvent("send", JsonValue(std::move(payload)));
    if (owner->onSend) owner->onSend(text, newline);
}

// ---------------------------------------------------------------------------
// Impl:: exÃ©cution d'un gestionnaire
// ---------------------------------------------------------------------------

JsonValue QuickJsRuntime::Impl::run(const Handler& handler,
                                    const std::string& screenId,
                                    const std::string& widgetId,
                                    const JsonObjectOrdered& event,
                                    const JsonObjectOrdered& values,
                                    JsonObjectOrdered& state,
                                    bool& prevented,
                                    bool& stopped) {
    prevented = false;
    stopped = false;
    preventedFlag = false;
    stoppedFlag = false;

    if (!ctx) return JsonValue(JsonNull{});
    currentScreen = screenId;
    currentWidget = widgetId;

    JSValue ctxObject = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, ctxObject, "event", jsonToJs(ctx, JsonValue(event)));
    JS_SetPropertyStr(ctx, ctxObject, "values", jsonToJs(ctx, JsonValue(values)));
    JS_SetPropertyStr(ctx, ctxObject, "state", jsonToJs(ctx, JsonValue(state)));
    JS_SetPropertyStr(ctx, ctxObject, "language", JS_NewString(ctx, handler.lang.c_str()));
    JS_SetPropertyStr(ctx, ctxObject, "screen", JS_NewString(ctx, screenId.c_str()));
    JS_SetPropertyStr(ctx, ctxObject, "widget", JS_NewString(ctx, widgetId.c_str()));

    JSValue screenData[1] = { JS_NewString(ctx, screenId.c_str()) };
    JS_SetPropertyStr(ctx, ctxObject, "setWidget",
                      JS_NewCFunctionData(ctx, &QuickJsApi::ctxSetWidget, 2, 0, 1, screenData));
    JS_FreeValue(ctx, screenData[0]);

    JS_SetPropertyStr(ctx, ctxObject, "update",
                      JS_NewCFunction(ctx, &QuickJsApi::ctxUpdate, "update", 2));
    JS_SetPropertyStr(ctx, ctxObject, "render",
                      JS_NewCFunction(ctx, &QuickJsApi::ctxRender, "render", 1));
    JS_SetPropertyStr(ctx, ctxObject, "emit",
                      JS_NewCFunction(ctx, &QuickJsApi::ctxEmit, "emit", 2));
    JS_SetPropertyStr(ctx, ctxObject, "send",
                      JS_NewCFunction(ctx, &QuickJsApi::ctxSend, "send", 2));
    JS_SetPropertyStr(ctx, ctxObject, "log",
                      JS_NewCFunction(ctx, &QuickJsApi::ctxLog, "log", 2));
    JS_SetPropertyStr(ctx, ctxObject, "preventDefault",
                      JS_NewCFunction(ctx, &QuickJsApi::ctxPreventDefault, "preventDefault", 0));
    JS_SetPropertyStr(ctx, ctxObject, "stopPropagation",
                      JS_NewCFunction(ctx, &QuickJsApi::ctxStopPropagation, "stopPropagation", 0));
    JS_SetPropertyStr(ctx, ctxObject, "exit",
                      JS_NewCFunction(ctx, &QuickJsApi::ctxExit, "exit", 1));

    // ctx.ssh est un raccourci vers tux.ssh.
    {
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue tux = JS_GetPropertyStr(ctx, global, "tux");
        JSValue ssh = JS_GetPropertyStr(ctx, tux, "ssh");
        JS_SetPropertyStr(ctx, ctxObject, "ssh", ssh);
        JS_FreeValue(ctx, tux);
        JS_FreeValue(ctx, global);
    }

    JSValue result = JS_UNDEFINED;

    if (handler.call.has_value()) {
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue fn = JS_GetPropertyStr(ctx, global, handler.call->c_str());
        JS_FreeValue(ctx, global);
        if (JS_IsFunction(ctx, fn)) {
            JSValue argument = ctxObject;
            result = JS_Call(ctx, fn, JS_UNDEFINED, 1, &argument);
        } else {
            owner->log("error", "handler function not found: " + *handler.call);
        }
        JS_FreeValue(ctx, fn);
    } else if (handler.code.isString()) {
        const std::string wrapped = "(function(ctx){" + *handler.code.asString() + "\n})";
        JSValue fn = JS_Eval(ctx, wrapped.c_str(), wrapped.size(), "handler",
                             JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(fn)) {
            owner->log("error", "handler compile error: " + takeException());
        } else {
            JSValue argument = ctxObject;
            result = JS_Call(ctx, fn, JS_UNDEFINED, 1, &argument);
            JS_FreeValue(ctx, fn);
        }
    }

    // RÃ©cupÃ¨re les Ã©ventuelles mutations de ctx.state.
    JSValue stateAfter = JS_GetPropertyStr(ctx, ctxObject, "state");
    if (JS_IsObject(stateAfter)) {
        std::string ignored;
        JsonValue converted = jsToJson(ctx, stateAfter, ignored);
        if (converted.isObject()) state = *converted.asObject();
    }
    JS_FreeValue(ctx, stateAfter);

    JsonValue output(JsonNull{});
    if (JS_IsException(result)) {
        owner->log("error", "handler error: " + takeException());
    } else {
        std::string ignored;
        output = jsToJson(ctx, result, ignored);
    }
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, ctxObject);

    if (preventedFlag) prevented = true;
    if (stoppedFlag) stopped = true;
    currentScreen.clear();
    currentWidget.clear();
    return output;
}

// ---------------------------------------------------------------------------
// QuickJsApi:: tux.*
// ---------------------------------------------------------------------------

JSValue QuickJsApi::tuxLog(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    std::string level = argc > 0 ? toCString(ctx, argv[0]) : "info";
    std::string message = argc > 1 ? toCString(ctx, argv[1]) : std::string();
    if (level.empty()) level = "info";
    self->owner->log(level, message);
    return JS_UNDEFINED;
}

JSValue QuickJsApi::tuxExit(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    int32_t code = 0;
    if (argc > 0) {
        if (JS_ToInt32(ctx, &code, argv[0]) < 0) code = 0;
    }
    self->exitRequested = true;
    self->exitCode = code;
    if (self->owner->onExit) self->owner->onExit();
    return JS_UNDEFINED;
}

JSValue QuickJsApi::tuxRender(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    if (argc < 1) return JS_ThrowTypeError(ctx, "tux.render expects a document");

    std::string error;
    JsonObjectOrdered document;
    try {
        if (JS_IsString(argv[0])) {
            const std::string text = toCString(ctx, argv[0]);
            JsonValue parsed = Json::parse(text, self->store.json5());
            if (!parsed.isObject()) {
                return JS_ThrowTypeError(ctx, "tux.render: document must be an object");
            }
            document = *parsed.asObject();
        } else if (JS_IsObject(argv[0])) {
            JsonValue parsed = jsToJson(ctx, argv[0], error);
            if (!parsed.isObject()) {
                return JS_ThrowTypeError(ctx, "tux.render: document must be an object");
            }
            document = *parsed.asObject();
        } else {
            return JS_ThrowTypeError(ctx, "tux.render expects an object or a JSON string");
        }
    } catch (const std::exception& e) {
        return JS_ThrowInternalError(ctx, "tux.render: %s", e.what());
    }

    if (!self->store.apply(document, error)) {
        self->dispatchEvent("error", errorPayload(error, "render"));
        return JS_ThrowInternalError(ctx, "tux.render: %s", error.c_str());
    }
    self->store.render();
    return JS_UNDEFINED;
}

JSValue QuickJsApi::tuxUpdate(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    if (argc < 2 || !JS_IsString(argv[0]) || !JS_IsObject(argv[1])) {
        return JS_ThrowTypeError(ctx, "tux.update expects (screenId, patch)");
    }
    const std::string screenId = toCString(ctx, argv[0]);
    std::string error;
    JsonValue patch = jsToJson(ctx, argv[1], error);
    if (!patch.isObject()) return JS_ThrowTypeError(ctx, "tux.update: patch must be an object");
    if (!self->store.update(screenId, *patch.asObject(), error)) {
        self->dispatchEvent("error", errorPayload(error, "update"));
        return JS_ThrowInternalError(ctx, "tux.update: %s", error.c_str());
    }
    self->store.render(screenId);
    return JS_UNDEFINED;
}

JSValue QuickJsApi::tuxSetWidget(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    if (argc < 3 || !JS_IsString(argv[0]) || !JS_IsString(argv[1]) || !JS_IsObject(argv[2])) {
        return JS_ThrowTypeError(ctx, "tux.setWidget expects (screenId, widgetId, patch)");
    }
    const std::string screenId = toCString(ctx, argv[0]);
    const std::string widgetId = toCString(ctx, argv[1]);
    std::string error;
    JsonValue patch = jsToJson(ctx, argv[2], error);
    if (!patch.isObject()) {
        return JS_ThrowTypeError(ctx, "tux.setWidget: patch must be an object");
    }
    if (!self->store.setWidget(screenId, widgetId, *patch.asObject(), error)) {
        self->dispatchEvent("error", errorPayload(error, "setWidget"));
        return JS_ThrowInternalError(ctx, "tux.setWidget: %s", error.c_str());
    }
    self->store.render(screenId);
    return JS_UNDEFINED;
}

JSValue QuickJsApi::tuxRenderScreen(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    const std::string screenId = argc > 0 && JS_IsString(argv[0]) ? toCString(ctx, argv[0]) : "";
    self->store.render(screenId);
    return JS_UNDEFINED;
}

JSValue QuickJsApi::tuxClear(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    if (argc > 0 && JS_IsString(argv[0])) self->store.clear(toCString(ctx, argv[0]));
    return JS_UNDEFINED;
}

JSValue QuickJsApi::tuxScreens(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    auto* self = impl(ctx);
    JSValue array = JS_NewArray(ctx);
    if (!self) return array;
    const std::vector<std::string> ids = self->store.screenIds();
    for (size_t i = 0; i < ids.size(); ++i) {
        JS_SetPropertyUint32(ctx, array, static_cast<uint32_t>(i),
                             JS_NewString(ctx, ids[i].c_str()));
    }
    return array;
}

JSValue QuickJsApi::tuxValues(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_NewObject(ctx);
    JsonValue values = (argc > 0 && JS_IsString(argv[0]))
        ? self->store.values(toCString(ctx, argv[0]))
        : self->store.allValues();
    return jsonToJs(ctx, values);
}

JSValue QuickJsApi::tuxOn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    if (argc < 2 || !JS_IsString(argv[0]) || !JS_IsFunction(ctx, argv[1])) {
        return JS_ThrowTypeError(ctx, "tux.on expects (event, handler)");
    }
    const std::string name = toCString(ctx, argv[0]);
    self->listeners[name].push_back(JS_DupValue(ctx, argv[1]));
    return JS_UNDEFINED;
}

JSValue QuickJsApi::tuxOff(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    if (argc < 2 || !JS_IsString(argv[0])) return JS_UNDEFINED;
    const std::string name = toCString(ctx, argv[0]);
    auto found = self->listeners.find(name);
    if (found == self->listeners.end()) return JS_UNDEFINED;
    auto& callbacks = found->second;
    for (auto it = callbacks.begin(); it != callbacks.end();) {
        if (JS_StrictEq(ctx, *it, argv[1])) {
            JS_FreeValue(ctx, *it);
            it = callbacks.erase(it);
        } else {
            ++it;
        }
    }
    return JS_UNDEFINED;
}

JSValue QuickJsApi::tuxEmit(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    if (argc < 1 || !JS_IsString(argv[0])) {
        return JS_ThrowTypeError(ctx, "tux.emit expects (name, data)");
    }
    const std::string name = toCString(ctx, argv[0]);
    std::string error;
    JsonValue data = argc > 1 ? jsToJson(ctx, argv[1], error) : JsonValue(JsonNull{});
    self->emitNamed(name, data);
    return JS_UNDEFINED;
}

JSValue QuickJsApi::setTimeout(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    return self ? self->addTimer(argv, argc, false) : JS_UNDEFINED;
}

JSValue QuickJsApi::clearTimeout(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    return self ? self->clearTimer(argv, argc) : JS_UNDEFINED;
}

JSValue QuickJsApi::setInterval(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    return self ? self->addTimer(argv, argc, true) : JS_UNDEFINED;
}

JSValue QuickJsApi::clearInterval(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    return self ? self->clearTimer(argv, argc) : JS_UNDEFINED;
}

// ---------------------------------------------------------------------------
// QuickJsApi:: SSH (stubs v1 : aucune clÃ© n'est exposÃ©e au script)
// ---------------------------------------------------------------------------

JSValue QuickJsApi::sshProfiles(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    return JS_NewArray(ctx);
}

JSValue QuickJsApi::sshProfile(JSContext*, JSValueConst, int, JSValueConst*) {
    return JS_NULL;
}

JSValue QuickJsApi::sshConnect(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    auto* self = impl(ctx);
    std::string name = "SshError";
    std::string message = "SSH n'est pas encore active dans ce build de TuxedoJS.";

    if (!self) {
        return JS_ThrowInternalError(ctx, "SSH runtime unavailable");
    }
    if (!self->hasPermission("ssh.connect")) {
        name = "PermissionError";
        message = "permission 'ssh.connect' absente de l'en-tete tuxedo:permissions";
    }

    self->owner->log("error", name + ": " + message);
    self->dispatchEvent("error", errorPayload(message, "ssh"));

    JSValue error = JS_NewError(ctx);
    JS_SetPropertyStr(ctx, error, "name", JS_NewString(ctx, name.c_str()));
    JS_SetPropertyStr(ctx, error, "message", JS_NewString(ctx, message.c_str()));

    JSValue functions[2] = { JS_UNDEFINED, JS_UNDEFINED };
    JSValue promise = JS_NewPromiseCapability(ctx, functions);
    JSValue argument = error;
    JSValue ignored = JS_Call(ctx, functions[1], JS_UNDEFINED, 1, &argument);
    JS_FreeValue(ctx, ignored);
    JS_FreeValue(ctx, functions[0]);
    JS_FreeValue(ctx, functions[1]);
    JS_FreeValue(ctx, error);
    return promise;
}

JSValue QuickJsApi::sshAttach(JSContext*, JSValueConst, int, JSValueConst*) {
    return JS_UNDEFINED;
}

JSValue QuickJsApi::sshDetach(JSContext*, JSValueConst, int, JSValueConst*) {
    return JS_UNDEFINED;
}

// ---------------------------------------------------------------------------
// QuickJsApi:: ctx.*
// ---------------------------------------------------------------------------

JSValue QuickJsApi::ctxSetWidget(JSContext* ctx, JSValueConst, int argc,
                                 JSValueConst* argv, int, JSValue* data) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    if (argc < 2 || !JS_IsString(argv[0]) || !JS_IsObject(argv[1])) {
        return JS_ThrowTypeError(ctx, "ctx.setWidget expects (widgetId, patch)");
    }
    const std::string screenId = toCString(ctx, data[0]);
    const std::string widgetId = toCString(ctx, argv[0]);
    std::string error;
    JsonValue patch = jsToJson(ctx, argv[1], error);
    if (!patch.isObject()) return JS_ThrowTypeError(ctx, "ctx.setWidget: patch must be an object");
    if (!self->store.setWidget(screenId, widgetId, *patch.asObject(), error)) {
        self->owner->log("error", "ctx.setWidget: " + error);
        return JS_UNDEFINED;
    }
    self->store.render(screenId);
    return JS_UNDEFINED;
}

JSValue QuickJsApi::ctxUpdate(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    std::string screenId;
    JsonValue patch(JsonNull{});
    std::string error;
    if (argc >= 2 && JS_IsString(argv[0])) {
        screenId = toCString(ctx, argv[0]);
        patch = jsToJson(ctx, argv[1], error);
    } else if (argc >= 1 && JS_IsObject(argv[0])) {
        screenId = self->currentScreen;
        patch = jsToJson(ctx, argv[0], error);
    } else {
        return JS_ThrowTypeError(ctx, "ctx.update expects (screenId, patch) or (patch)");
    }
    if (!patch.isObject()) return JS_ThrowTypeError(ctx, "ctx.update: patch must be an object");
    if (!self->store.update(screenId, *patch.asObject(), error)) {
        self->owner->log("error", "ctx.update: " + error);
        return JS_UNDEFINED;
    }
    self->store.render(screenId);
    return JS_UNDEFINED;
}

JSValue QuickJsApi::ctxRender(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    // ctx.render() / ctx.render(screenId) / ctx.render(patch)
    if (argc >= 1 && JS_IsObject(argv[0]) && !JS_IsString(argv[0])) {
        std::string err;
        JsonValue patch = jsToJson(ctx, argv[0], err);
        if (patch.isObject()) {
            self->store.update(self->currentScreen, *patch.asObject(), err);
            self->store.render(self->currentScreen);
            return JS_UNDEFINED;
        }
    }
    const std::string screenId = argc > 0 && JS_IsString(argv[0])
        ? toCString(ctx, argv[0])
        : self->currentScreen;
    self->store.render(screenId);
    return JS_UNDEFINED;
}

JSValue QuickJsApi::ctxEmit(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    if (argc < 1 || !JS_IsString(argv[0])) {
        return JS_ThrowTypeError(ctx, "ctx.emit expects (name, data)");
    }
    const std::string name = toCString(ctx, argv[0]);
    std::string error;
    JsonValue data = argc > 1 ? jsToJson(ctx, argv[1], error) : JsonValue(JsonNull{});
    self->emitNamed(name, data);
    return JS_UNDEFINED;
}

JSValue QuickJsApi::ctxSend(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    const std::string text = argc > 0 ? toCString(ctx, argv[0]) : std::string();
    bool newline = true;
    if (argc > 1) newline = JS_ToBool(ctx, argv[1]) != 0;
    self->sendText(text, newline);
    return JS_UNDEFINED;
}

JSValue QuickJsApi::ctxLog(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    return tuxLog(ctx, JS_UNDEFINED, argc, argv);
}

JSValue QuickJsApi::ctxPreventDefault(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    if (auto* self = impl(ctx)) self->preventedFlag = true;
    return JS_UNDEFINED;
}

JSValue QuickJsApi::ctxStopPropagation(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    if (auto* self = impl(ctx)) self->stoppedFlag = true;
    return JS_UNDEFINED;
}

JSValue QuickJsApi::ctxExit(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    return tuxExit(ctx, JS_UNDEFINED, argc, argv);
}

// ---------------------------------------------------------------------------
// QuickJsRuntime : forwarding public
// ---------------------------------------------------------------------------

QuickJsRuntime::QuickJsRuntime(UiStore& store)
    : impl_(new Impl(this, store)) {}

QuickJsRuntime::~QuickJsRuntime() = default;

bool QuickJsRuntime::init(std::string& error) { return impl_->init(error); }
bool QuickJsRuntime::reset(std::string& error) { return impl_->reset(error); }
bool QuickJsRuntime::installApi(std::string& error) { return impl_->installApi(error); }

bool QuickJsRuntime::evalSource(const std::string& source, const std::string& filename,
                                std::string& error) {
    return impl_->eval(source, filename, true, error);
}

bool QuickJsRuntime::evalFile(const std::string& path, std::string& error) {
    std::ifstream input(path.c_str(), std::ios::binary);
    if (!input) {
        error = "cannot open script: " + path;
        return false;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return impl_->eval(buffer.str(), path, true, error);
}

void QuickJsRuntime::pump() { impl_->pump(); }

void QuickJsRuntime::setViewport(int width, int height) { impl_->setViewport(width, height); }

void QuickJsRuntime::requestExit(int code) {
    impl_->exitRequested = true;
    impl_->exitCode = code;
    if (onExit) onExit();
}

bool QuickJsRuntime::exitRequested() const { return impl_->exitRequested; }
int QuickJsRuntime::exitCode() const { return impl_->exitCode; }

JsonValue QuickJsRuntime::run(const Handler& handler,
                              const std::string& screenId,
                              const std::string& widgetId,
                              const JsonObjectOrdered& event,
                              const JsonObjectOrdered& values,
                              JsonObjectOrdered& state,
                              bool& prevented,
                              bool& stopped) {
    return impl_->run(handler, screenId, widgetId, event, values, state, prevented, stopped);
}

void QuickJsRuntime::log(const std::string& level, const std::string& message) {
    if (onLog) onLog(level, message);
    else std::fprintf(stderr, "[%s] %s\n", level.c_str(), message.c_str());
}

void QuickJsRuntime::emit(const std::string&, const std::string&,
                          const std::string& name, const JsonValue& data) {
    impl_->emitNamed(name, data);
}

void QuickJsRuntime::send(const std::string& text, bool newline) {
    impl_->sendText(text, newline);
}

void QuickJsRuntime::script(const std::string& data) {
    if (onScript) onScript(data);
    log("info", "script: " + data);
}

void QuickJsRuntime::error(const std::string& message) {
    log("error", message);
    if (onError) onError(message);
    impl_->dispatchEvent("error", errorPayload(message, "runtime"));
}

} // namespace sm





