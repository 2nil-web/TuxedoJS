#include "core/QuickJsRuntime.h"
#include "core/Json.h"
#include "core/Widgets.h"
#include "net/NetworkInfo.h"
#include "net/WakeOnLan.h"
#include "ssh/SshService.h"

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

    struct PendingPromise {
        JSValue resolve = JS_UNDEFINED;
        JSValue reject = JS_UNDEFINED;
        std::string kind; // "connect" | "exec" | "shell"
        std::string connId;
        std::string shellId;
    };

    QuickJsRuntime* owner = nullptr;
    UiStore& store;
    SshService ssh;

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
    std::vector<std::string> extraPermissions; // accordees par le magasin
    std::string startupFunction; // vide => "main"

    // SSH
    int nextReqId = 1;
    std::map<int, PendingPromise> pending;
    std::map<std::string, JSValue> shellObjects; // shellId -> JS object (shell)
    std::map<std::string, std::vector<JSValue>> shellListeners; // "shellId:event" -> callbacks
    std::string attachedShellId;

    Impl(QuickJsRuntime* o, UiStore& s) : owner(o), store(s), ssh() {}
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

    // SSH helpers
    JSValue makePromise(int reqId, const std::string& kind, const std::string& connId = {}, const std::string& shellId = {});
    void rejectPending(int reqId, const std::string& name, const std::string& message);
    void resolvePending(int reqId, JSValue value); // consumes value
    void pumpSshEvents();
    JSValue makeConnObject(const std::string& connId, const SshConnectionInfo& info);
    JSValue makeShellObject(const std::string& connId, const std::string& shellId, int cols, int rows);
    void emitShellEvent(const std::string& shellId, const std::string& event, JSValue data); // consumes data
    void clearSshState();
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
    static JSValue tuxClearLog(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxExit(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxRender(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxUpdate(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxSetWidget(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxRenderScreen(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxClear(JSContext*, JSValueConst, int, JSValueConst*);

    // console.*
    static JSValue consoleLog(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue consoleInfo(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue consoleWarn(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue consoleError(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue consoleDebug(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue consoleClear(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxScreens(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxValues(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxOn(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxOff(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue tuxEmit(JSContext*, JSValueConst, int, JSValueConst*);

    static JSValue setTimeout(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue clearTimeout(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue setInterval(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue clearInterval(JSContext*, JSValueConst, int, JSValueConst*);

    static JSValue netWakeOnLan(JSContext*, JSValueConst, int, JSValueConst*);
    static JSValue netInterfaces(JSContext*, JSValueConst, int, JSValueConst*);

    static JSValue sshKeys(JSContext*, JSValueConst, int, JSValueConst*);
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
        ssh.shutdown();
        for (auto& kv : pending) { JS_FreeValue(ctx, kv.second.resolve); JS_FreeValue(ctx, kv.second.reject); }
        pending.clear();
        for (auto& kv : shellListeners) { for (auto cb : kv.second) JS_FreeValue(ctx, cb); }
        shellListeners.clear();
        for (auto& kv : shellObjects) JS_FreeValue(ctx, kv.second);
        shellObjects.clear();
        attachedShellId.clear();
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
    JS_SetPropertyStr(ctx, tux, "clearLog", JS_NewCFunction(ctx, &QuickJsApi::tuxClearLog, "clearLog", 0));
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

    JSValue console = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, console, "log", JS_NewCFunction(ctx, &QuickJsApi::consoleLog, "log", 1));
    JS_SetPropertyStr(ctx, console, "info", JS_NewCFunction(ctx, &QuickJsApi::consoleInfo, "info", 1));
    JS_SetPropertyStr(ctx, console, "warn", JS_NewCFunction(ctx, &QuickJsApi::consoleWarn, "warn", 1));
    JS_SetPropertyStr(ctx, console, "error", JS_NewCFunction(ctx, &QuickJsApi::consoleError, "error", 1));
    JS_SetPropertyStr(ctx, console, "debug", JS_NewCFunction(ctx, &QuickJsApi::consoleDebug, "debug", 1));
    JS_SetPropertyStr(ctx, console, "clear", JS_NewCFunction(ctx, &QuickJsApi::consoleClear, "clear", 0));
    JS_SetPropertyStr(ctx, global, "console", console);

    JSValue ssh = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, ssh, "keys", JS_NewCFunction(ctx, &QuickJsApi::sshKeys, "keys", 0));
    JS_SetPropertyStr(ctx, ssh, "connect", JS_NewCFunction(ctx, &QuickJsApi::sshConnect, "connect", 2));
    JS_SetPropertyStr(ctx, ssh, "attach", JS_NewCFunction(ctx, &QuickJsApi::sshAttach, "attach", 1));
    JS_SetPropertyStr(ctx, ssh, "detach", JS_NewCFunction(ctx, &QuickJsApi::sshDetach, "detach", 0));
    JS_SetPropertyStr(ctx, tux, "ssh", ssh);

    JSValue net = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, net, "wakeOnLan", JS_NewCFunction(ctx, &QuickJsApi::netWakeOnLan, "wakeOnLan", 2));
    JS_SetPropertyStr(ctx, net, "interfaces", JS_NewCFunction(ctx, &QuickJsApi::netInterfaces, "interfaces", 0));
    JS_SetPropertyStr(ctx, tux, "net", net);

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
            // En-tete illisible : on conserve les permissions implicites.
        }
        break;
    }
    // Les permissions du magasin remplacent l'en-tete quand elles sont definies.
    if (!extraPermissions.empty()) {
        permissions = extraPermissions;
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
        const std::string fnName = startupFunction.empty() ? "main" : startupFunction;
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue startFn = JS_GetPropertyStr(ctx, global, fnName.c_str());
        JS_FreeValue(ctx, global);
        if (JS_IsFunction(ctx, startFn)) {
            JSValue result = JS_Call(ctx, startFn, JS_UNDEFINED, 0, nullptr);
            if (JS_IsException(result)) {
                error = takeException();
                JS_FreeValue(ctx, result);
                JS_FreeValue(ctx, startFn);
                return false;
            }
            JS_FreeValue(ctx, result);
        } else if (!startupFunction.empty()) {
            JS_FreeValue(ctx, startFn);
            error = "Fonction de demarrage introuvable: " + startupFunction;
            return false;
        }
        JS_FreeValue(ctx, startFn);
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

    pumpSshEvents();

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

static std::string joinConsoleArgs(JSContext* ctx, int argc, JSValueConst* argv) {
    std::string out;
    for (int i = 0; i < argc; ++i) {
        if (i) out += " ";
        out += toCString(ctx, argv[i]);
    }
    return out;
}

JSValue QuickJsApi::tuxLog(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    std::string level = argc > 0 ? toCString(ctx, argv[0]) : "info";
    std::string message = argc > 1 ? toCString(ctx, argv[1]) : std::string();
    if (level.empty()) level = "info";
    self->owner->log(level, message);
    return JS_UNDEFINED;
}

JSValue QuickJsApi::tuxClearLog(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    if (self->owner->onClearLog) self->owner->onClearLog();
    return JS_UNDEFINED;
}

static JSValue consoleLogImpl(JSContext* ctx, int argc, JSValueConst* argv, const char* level) {
    auto* self = QuickJsApi::impl(ctx);
    if (!self) return JS_UNDEFINED;
    self->owner->log(level ? level : "info", joinConsoleArgs(ctx, argc, argv));
    return JS_UNDEFINED;
}

JSValue QuickJsApi::consoleLog(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) { return consoleLogImpl(ctx, argc, argv, "log"); }
JSValue QuickJsApi::consoleInfo(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) { return consoleLogImpl(ctx, argc, argv, "info"); }
JSValue QuickJsApi::consoleWarn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) { return consoleLogImpl(ctx, argc, argv, "warn"); }
JSValue QuickJsApi::consoleError(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) { return consoleLogImpl(ctx, argc, argv, "error"); }
JSValue QuickJsApi::consoleDebug(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) { return consoleLogImpl(ctx, argc, argv, "debug"); }
JSValue QuickJsApi::consoleClear(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    auto* self = impl(ctx);
    if (!self) return JS_UNDEFINED;
    if (self->owner->onClearLog) self->owner->onClearLog();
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
    if (argc > 0 && JS_IsString(argv[0])) {
        self->store.clear(toCString(ctx, argv[0]));
    } else {
        // Compat/convenience: no screenId => clear debug log window.
        if (self->owner->onClearLog) self->owner->onClearLog();
    }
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
// SSH helpers (runtime, cote JS thread)
// ---------------------------------------------------------------------------

static JSValue makeJsError(JSContext* ctx, const std::string& name, const std::string& message) {
    JSValue error = JS_NewError(ctx);
    JS_SetPropertyStr(ctx, error, "name", JS_NewString(ctx, name.c_str()));
    JS_SetPropertyStr(ctx, error, "message", JS_NewString(ctx, message.c_str()));
    return error;
}

JSValue QuickJsRuntime::Impl::makePromise(int reqId, const std::string& kind,
                                          const std::string& connId, const std::string& shellId) {
    JSValue funcs[2] = { JS_UNDEFINED, JS_UNDEFINED };
    JSValue promise = JS_NewPromiseCapability(ctx, funcs);
    if (JS_IsException(promise)) { JS_FreeValue(ctx, funcs[0]); JS_FreeValue(ctx, funcs[1]); return promise; }
    PendingPromise p; p.resolve = JS_DupValue(ctx, funcs[0]); p.reject = JS_DupValue(ctx, funcs[1]); p.kind = kind; p.connId = connId; p.shellId = shellId;
    pending[reqId] = p;
    JS_FreeValue(ctx, funcs[0]); JS_FreeValue(ctx, funcs[1]);
    return promise;
}

void QuickJsRuntime::Impl::rejectPending(int reqId, const std::string& name, const std::string& message) {
    auto it = pending.find(reqId); if (it == pending.end()) return; PendingPromise p = it->second; pending.erase(it);
    JSValue err = makeJsError(ctx, name, message); JSValue ret = JS_Call(ctx, p.reject, JS_UNDEFINED, 1, &err);
    JS_FreeValue(ctx, ret); JS_FreeValue(ctx, err); JS_FreeValue(ctx, p.resolve); JS_FreeValue(ctx, p.reject);
}

void QuickJsRuntime::Impl::resolvePending(int reqId, JSValue value) {
    auto it = pending.find(reqId); if (it == pending.end()) { JS_FreeValue(ctx, value); return; } PendingPromise p = it->second; pending.erase(it);
    JSValue ret = JS_Call(ctx, p.resolve, JS_UNDEFINED, 1, &value);
    JS_FreeValue(ctx, ret); JS_FreeValue(ctx, value); JS_FreeValue(ctx, p.resolve); JS_FreeValue(ctx, p.reject);
}

void QuickJsRuntime::Impl::emitShellEvent(const std::string& shellId, const std::string& event, JSValue data) {
    const std::string key = shellId + ":" + event;
    auto it = shellListeners.find(key);
    if (it == shellListeners.end() || it->second.empty()) { JS_FreeValue(ctx, data); return; }
    std::vector<JSValue> cbs = it->second;
    for (JSValue cb : cbs) {
        JSValue dupCb = JS_DupValue(ctx, cb); JSValue arg = JS_DupValue(ctx, data);
        JSValue ret = JS_Call(ctx, dupCb, JS_UNDEFINED, 1, &arg);
        if (JS_IsException(ret)) { JSValue ex = JS_GetException(ctx); JS_FreeValue(ctx, ex); }
        JS_FreeValue(ctx, ret); JS_FreeValue(ctx, arg); JS_FreeValue(ctx, dupCb);
    }
    JS_FreeValue(ctx, data);
}

void QuickJsRuntime::Impl::clearSshState() {
    ssh.shutdown();
    for (auto& kv : pending) {
        JSValue err = makeJsError(ctx, "SshError", "Runtime reset");
        JSValue ret = JS_Call(ctx, kv.second.reject, JS_UNDEFINED, 1, &err);
        JS_FreeValue(ctx, ret); JS_FreeValue(ctx, err); JS_FreeValue(ctx, kv.second.resolve); JS_FreeValue(ctx, kv.second.reject);
    }
    pending.clear();
    for (auto& kv : shellListeners) { for (JSValue cb : kv.second) JS_FreeValue(ctx, cb); }
    shellListeners.clear();
    for (auto& kv : shellObjects) JS_FreeValue(ctx, kv.second);
    shellObjects.clear();
    attachedShellId.clear();
}

static JSValue jsConnExec(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int, JSValue*);
static JSValue jsConnShell(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int, JSValue*);
static JSValue jsConnClose(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int, JSValue*);
static JSValue jsConnOn(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int, JSValue*);
static JSValue jsShellWrite(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int, JSValue*);
static JSValue jsShellResize(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int, JSValue*);
static JSValue jsShellClose(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int, JSValue*);
static JSValue jsShellOn(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int, JSValue*);
static JSValue jsShellOnData(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int, JSValue*);

static std::string getStrProp(JSContext* ctx, JSValueConst obj, const char* name) {
    JSValue v = JS_GetPropertyStr(ctx, obj, name); std::string s = toCString(ctx, v); JS_FreeValue(ctx, v); return s;
}

JSValue QuickJsRuntime::Impl::makeConnObject(const std::string& connId, const SshConnectionInfo& info) {
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "id", JS_NewString(ctx, connId.c_str()));
    JS_SetPropertyStr(ctx, obj, "_id", JS_NewString(ctx, connId.c_str()));
    JS_SetPropertyStr(ctx, obj, "connected", JS_NewBool(ctx, 1));
    // "profile" kept as connection descriptor (no stored TuxedoSSH profile / no secret).
    JSValue profile = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, profile, "host", JS_NewString(ctx, info.host.c_str()));
    JS_SetPropertyStr(ctx, profile, "port", JS_NewInt32(ctx, info.port));
    JS_SetPropertyStr(ctx, profile, "user", JS_NewString(ctx, info.user.c_str()));
    JS_SetPropertyStr(ctx, profile, "auth", JS_NewString(ctx, info.auth.c_str()));
    JS_SetPropertyStr(ctx, profile, "hasSecret", JS_NewBool(ctx, info.hasSecret));
    if (!info.keyId.empty()) JS_SetPropertyStr(ctx, profile, "keyId", JS_NewString(ctx, info.keyId.c_str()));
    JS_SetPropertyStr(ctx, obj, "profile", profile);
    JS_SetPropertyStr(ctx, obj, "exec", JS_NewCFunctionData(ctx, &jsConnExec, 2, 0, 0, nullptr));
    JS_SetPropertyStr(ctx, obj, "shell", JS_NewCFunctionData(ctx, &jsConnShell, 1, 0, 0, nullptr));
    JS_SetPropertyStr(ctx, obj, "close", JS_NewCFunctionData(ctx, &jsConnClose, 0, 0, 0, nullptr));
    JS_SetPropertyStr(ctx, obj, "on", JS_NewCFunctionData(ctx, &jsConnOn, 2, 0, 0, nullptr));
    return obj;
}

JSValue QuickJsRuntime::Impl::makeShellObject(const std::string& connId, const std::string& shellId, int cols, int rows) {
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "id", JS_NewString(ctx, shellId.c_str()));
    JS_SetPropertyStr(ctx, obj, "_connId", JS_NewString(ctx, connId.c_str()));
    JS_SetPropertyStr(ctx, obj, "cols", JS_NewInt32(ctx, cols));
    JS_SetPropertyStr(ctx, obj, "rows", JS_NewInt32(ctx, rows));
    JS_SetPropertyStr(ctx, obj, "write", JS_NewCFunctionData(ctx, &jsShellWrite, 1, 0, 0, nullptr));
    JS_SetPropertyStr(ctx, obj, "resize", JS_NewCFunctionData(ctx, &jsShellResize, 2, 0, 0, nullptr));
    JS_SetPropertyStr(ctx, obj, "close", JS_NewCFunctionData(ctx, &jsShellClose, 0, 0, 0, nullptr));
    JS_SetPropertyStr(ctx, obj, "on", JS_NewCFunctionData(ctx, &jsShellOn, 2, 0, 0, nullptr));
    JS_SetPropertyStr(ctx, obj, "onData", JS_NewCFunctionData(ctx, &jsShellOnData, 1, 0, 0, nullptr));
    shellObjects[shellId] = JS_DupValue(ctx, obj);
    return obj;
}

static JSValue jsConnExec(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int, JSValue*) {
    auto* self = QuickJsApi::impl(ctx); if (!self) return JS_ThrowInternalError(ctx, "no runtime");
    if (!self->hasPermission("ssh.exec")) { JSValue f[2]={JS_UNDEFINED,JS_UNDEFINED}; JSValue p=JS_NewPromiseCapability(ctx,f); JSValue err=makeJsError(ctx,"PermissionError","permission 'ssh.exec' absente de l'en-tete tuxedo:permissions"); JSValue r=JS_Call(ctx,f[1],JS_UNDEFINED,1,&err); JS_FreeValue(ctx,r); JS_FreeValue(ctx,err); JS_FreeValue(ctx,f[0]); JS_FreeValue(ctx,f[1]); return p; }
    const std::string connId = getStrProp(ctx, this_val, "_id");
    std::string command = argc > 0 ? toCString(ctx, argv[0]) : "";
    int timeoutMs = 30000; size_t maxBytes = 1024 * 1024; std::string stdinData;
    if (argc > 1 && JS_IsObject(argv[1])) { JSValue v; v=JS_GetPropertyStr(ctx,argv[1],"timeoutMs"); if(JS_IsNumber(v)){int64_t t=30000; JS_ToInt64(ctx,&t,v); timeoutMs=(int)t;} JS_FreeValue(ctx,v); v=JS_GetPropertyStr(ctx,argv[1],"maxBytes"); if(JS_IsNumber(v)){int64_t m=1048576; JS_ToInt64(ctx,&m,v); if(m>0) maxBytes=(size_t)m;} JS_FreeValue(ctx,v); v=JS_GetPropertyStr(ctx,argv[1],"stdin"); if(JS_IsString(v)) stdinData=toCString(ctx,v); JS_FreeValue(ctx,v); }
    auto conn = self->ssh.get(connId);
    if (!conn) { JSValue f[2]={JS_UNDEFINED,JS_UNDEFINED}; JSValue p=JS_NewPromiseCapability(ctx,f); JSValue err=makeJsError(ctx,"SshError","Connexion SSH inconnue/fermee"); JSValue r=JS_Call(ctx,f[1],JS_UNDEFINED,1,&err); JS_FreeValue(ctx,r); JS_FreeValue(ctx,err); JS_FreeValue(ctx,f[0]); JS_FreeValue(ctx,f[1]); return p; }
    const int reqId = self->nextReqId++; JSValue promise = self->makePromise(reqId, "exec", connId); conn->requestExec(reqId, command, timeoutMs, maxBytes, stdinData); return promise;
}

static JSValue jsConnShell(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int, JSValue*) {
    auto* self = QuickJsApi::impl(ctx); if (!self) return JS_ThrowInternalError(ctx, "no runtime");
    if (!self->hasPermission("ssh.shell")) { JSValue f[2]={JS_UNDEFINED,JS_UNDEFINED}; JSValue p=JS_NewPromiseCapability(ctx,f); JSValue err=makeJsError(ctx,"PermissionError","permission 'ssh.shell' absente de l'en-tete tuxedo:permissions"); JSValue r=JS_Call(ctx,f[1],JS_UNDEFINED,1,&err); JS_FreeValue(ctx,r); JS_FreeValue(ctx,err); JS_FreeValue(ctx,f[0]); JS_FreeValue(ctx,f[1]); return p; }
    const std::string connId = getStrProp(ctx, this_val, "_id");
    int cols = 100, rows = 30; std::string term = "xterm-256color";
    if (argc > 0 && JS_IsObject(argv[0])) { JSValue v; v=JS_GetPropertyStr(ctx,argv[0],"cols"); if(JS_IsNumber(v)){int32_t n=100; JS_ToInt32(ctx,&n,v); cols=n;} JS_FreeValue(ctx,v); v=JS_GetPropertyStr(ctx,argv[0],"rows"); if(JS_IsNumber(v)){int32_t n=30; JS_ToInt32(ctx,&n,v); rows=n;} JS_FreeValue(ctx,v); v=JS_GetPropertyStr(ctx,argv[0],"term"); if(JS_IsString(v)) term=toCString(ctx,v); JS_FreeValue(ctx,v); }
    auto conn = self->ssh.get(connId);
    if (!conn) { JSValue f[2]={JS_UNDEFINED,JS_UNDEFINED}; JSValue p=JS_NewPromiseCapability(ctx,f); JSValue err=makeJsError(ctx,"SshError","Connexion SSH inconnue/fermee"); JSValue r=JS_Call(ctx,f[1],JS_UNDEFINED,1,&err); JS_FreeValue(ctx,r); JS_FreeValue(ctx,err); JS_FreeValue(ctx,f[0]); JS_FreeValue(ctx,f[1]); return p; }
    const int reqId = self->nextReqId++; JSValue promise = self->makePromise(reqId, "shell", connId); conn->requestOpenShell(reqId, cols, rows, term); return promise;
}

static JSValue jsConnClose(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int, JSValue*) {
    auto* self = QuickJsApi::impl(ctx); if (!self) return JS_UNDEFINED; const std::string connId = getStrProp(ctx, this_val, "_id");
    auto conn = self->ssh.get(connId); if (conn) conn->requestClose();
    JSValue dup = JS_DupValue(ctx, this_val); JS_SetPropertyStr(ctx, dup, "connected", JS_NewBool(ctx, 0)); JS_FreeValue(ctx, dup); return JS_UNDEFINED;
}
static JSValue jsConnOn(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int, JSValue*) {
    auto* self = QuickJsApi::impl(ctx); if (!self || argc < 2 || !JS_IsString(argv[0]) || !JS_IsFunction(ctx, argv[1])) return JS_UNDEFINED;
    const std::string connId = getStrProp(ctx, this_val, "_id"); const std::string event = toCString(ctx, argv[0]);
    self->shellListeners[connId + ":" + event].push_back(JS_DupValue(ctx, argv[1])); return JS_UNDEFINED;
}
static JSValue jsShellWrite(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int, JSValue*) {
    auto* self = QuickJsApi::impl(ctx); if (!self) return JS_UNDEFINED; if (!self->hasPermission("ssh.shell")) return JS_ThrowTypeError(ctx, "PermissionError: ssh.shell");
    const std::string shellId = getStrProp(ctx, this_val, "id"); const std::string connId = getStrProp(ctx, this_val, "_connId"); std::string text = argc > 0 ? toCString(ctx, argv[0]) : "";
    auto conn = self->ssh.get(connId); if (conn) conn->requestShellWrite(shellId, text); return JS_UNDEFINED;
}
static JSValue jsShellResize(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int, JSValue*) {
    auto* self = QuickJsApi::impl(ctx); if (!self) return JS_UNDEFINED; if (!self->hasPermission("ssh.shell")) return JS_ThrowTypeError(ctx, "PermissionError: ssh.shell");
    const std::string shellId = getStrProp(ctx, this_val, "id"); const std::string connId = getStrProp(ctx, this_val, "_connId"); int cols=100, rows=30; if(argc>0) JS_ToInt32(ctx,&cols,argv[0]); if(argc>1) JS_ToInt32(ctx,&rows,argv[1]);
    auto conn = self->ssh.get(connId); if (conn) conn->requestShellResize(shellId, cols, rows);
    JSValue dup = JS_DupValue(ctx, this_val); JS_SetPropertyStr(ctx, dup, "cols", JS_NewInt32(ctx, cols)); JS_SetPropertyStr(ctx, dup, "rows", JS_NewInt32(ctx, rows)); JS_FreeValue(ctx, dup); return JS_UNDEFINED;
}
static JSValue jsShellClose(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int, JSValue*) {
    auto* self = QuickJsApi::impl(ctx); if (!self) return JS_UNDEFINED; const std::string shellId = getStrProp(ctx, this_val, "id"); const std::string connId = getStrProp(ctx, this_val, "_connId");
    auto conn = self->ssh.get(connId); if (conn) conn->requestShellClose(shellId); if (self->attachedShellId == shellId) self->attachedShellId.clear(); return JS_UNDEFINED;
}
static JSValue jsShellOn(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int, JSValue*) {
    auto* self = QuickJsApi::impl(ctx); if (!self || argc < 2 || !JS_IsString(argv[0]) || !JS_IsFunction(ctx, argv[1])) return JS_UNDEFINED;
    const std::string shellId = getStrProp(ctx, this_val, "id"); const std::string event = toCString(ctx, argv[0]); self->shellListeners[shellId + ":" + event].push_back(JS_DupValue(ctx, argv[1])); return JS_UNDEFINED;
}
static JSValue jsShellOnData(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int, JSValue*) {
    auto* self = QuickJsApi::impl(ctx); if (!self || argc < 1 || !JS_IsFunction(ctx, argv[0])) return JS_UNDEFINED;
    const std::string shellId = getStrProp(ctx, this_val, "id"); self->shellListeners[shellId + ":data"].push_back(JS_DupValue(ctx, argv[0])); return JS_UNDEFINED;
}

void QuickJsRuntime::Impl::pumpSshEvents() {
    if (!ctx) return;
    auto events = ssh.poll();
    for (auto& ev : events) {
        switch (ev.kind) {
            case SshEvent::Kind::Connected: {
                auto it = pending.find(ev.reqId); std::string kind = (it != pending.end()) ? it->second.kind : std::string();
                if (kind == "connect") {
                    auto conn = ssh.get(ev.connId); SshConnectionInfo info;
                    if (conn) info = conn->info();
                    JSValue obj = makeConnObject(ev.connId, info); resolvePending(ev.reqId, obj);
                }
                break;
            }
            case SshEvent::Kind::ConnectError:
                rejectPending(ev.reqId, ev.name.empty()?"SshError":ev.name, ev.message); break;
            case SshEvent::Kind::ExecDone: {
                if (ev.exec.ok) {
                    JSValue obj = JS_NewObject(ctx);
                    JS_SetPropertyStr(ctx, obj, "code", JS_NewInt32(ctx, ev.exec.code));
                    JS_SetPropertyStr(ctx, obj, "stdout", JS_NewStringLen(ctx, ev.exec.out.data(), ev.exec.out.size()));
                    JS_SetPropertyStr(ctx, obj, "stderr", JS_NewStringLen(ctx, ev.exec.err.data(), ev.exec.err.size()));
                    JS_SetPropertyStr(ctx, obj, "truncated", JS_NewBool(ctx, ev.exec.truncated));
                    resolvePending(ev.reqId, obj);
                } else {
                    rejectPending(ev.reqId, ev.exec.name.empty()?"SshError":ev.exec.name, ev.exec.message);
                }
                break;
            }
            case SshEvent::Kind::ShellOpened: {
                auto it = pending.find(ev.reqId); std::string connId = (it != pending.end()) ? it->second.connId : ev.connId;
                JSValue shellObj = makeShellObject(connId, ev.shellId, ev.cols, ev.rows); resolvePending(ev.reqId, shellObj); break;
            }
            case SshEvent::Kind::ShellError:
                rejectPending(ev.reqId, ev.name.empty()?"SshError":ev.name, ev.message); break;
            case SshEvent::Kind::ShellData: {
                JSValue data = JS_NewStringLen(ctx, ev.text.data(), ev.text.size()); emitShellEvent(ev.shellId, "data", data); break;
            }
            case SshEvent::Kind::ShellClose: {
                JSValue data = JS_NewObject(ctx); JS_SetPropertyStr(ctx, data, "id", JS_NewString(ctx, ev.shellId.c_str()));
                emitShellEvent(ev.shellId, "close", data);
                { auto itObj = shellObjects.find(ev.shellId); if (itObj != shellObjects.end()) { JS_FreeValue(ctx, itObj->second); shellObjects.erase(itObj); }
                  std::vector<std::string> keys; for (auto& kv : shellListeners) if (kv.first.rfind(ev.shellId + ":", 0) == 0) keys.push_back(kv.first);
                  for (auto& k : keys) { for (auto cb : shellListeners[k]) JS_FreeValue(ctx, cb); shellListeners.erase(k); }
                  if (attachedShellId == ev.shellId) attachedShellId.clear(); }
                break;
            }
            case SshEvent::Kind::ConnClosed: {
                JSValue data = JS_NewObject(ctx); JS_SetPropertyStr(ctx, data, "id", JS_NewString(ctx, ev.connId.c_str()));
                auto it = shellListeners.find(ev.connId + ":close");
                if (it != shellListeners.end()) { std::vector<JSValue> cbs = it->second; for (JSValue cb : cbs) { JSValue dupCb=JS_DupValue(ctx,cb); JSValue arg=JS_DupValue(ctx,data); JSValue ret=JS_Call(ctx,dupCb,JS_UNDEFINED,1,&arg); if(JS_IsException(ret)){JSValue ex=JS_GetException(ctx); JS_FreeValue(ctx,ex);} JS_FreeValue(ctx,ret); JS_FreeValue(ctx,arg); JS_FreeValue(ctx,dupCb); } }
                JS_FreeValue(ctx, data); ssh.remove(ev.connId); break;
            }
            case SshEvent::Kind::ConnError:
                rejectPending(ev.reqId, ev.name.empty()?"SshError":ev.name, ev.message); break;
        }
    }
}

// ---------------------------------------------------------------------------
// QuickJsApi:: net
// ---------------------------------------------------------------------------

JSValue QuickJsApi::netWakeOnLan(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx);
    if (!self) return JS_ThrowInternalError(ctx, "Runtime unavailable");
    if (!self->hasPermission("net.wol")) {
        return JS_Throw(ctx, makeJsError(ctx, "PermissionError",
            "permission 'net.wol' absente de l'en-tete tuxedo:permissions"));
    }
    if (argc < 1 || !JS_IsString(argv[0])) {
        return JS_ThrowTypeError(ctx, "wakeOnLan expects (mac, options?)");
    }
    const std::string mac = toCString(ctx, argv[0]);
    std::string target = "255.255.255.255";
    int port = 9;
    if (argc >= 2 && JS_IsObject(argv[1])) {
        JSValue v;
        v = JS_GetPropertyStr(ctx, argv[1], "broadcast");
        if (JS_IsString(v)) target = toCString(ctx, v);
        JS_FreeValue(ctx, v);
        v = JS_GetPropertyStr(ctx, argv[1], "host");
        if (JS_IsString(v)) target = toCString(ctx, v);
        JS_FreeValue(ctx, v);
        v = JS_GetPropertyStr(ctx, argv[1], "port");
        if (JS_IsNumber(v)) { int32_t n = port; JS_ToInt32(ctx, &n, v); port = n; }
        JS_FreeValue(ctx, v);
    }
    std::string error;
    const WolResult res = sendWakeOnLan(mac, target, port, error);
    if (!res.ok) {
        return JS_Throw(ctx, makeJsError(ctx, "WolError",
            error.empty() ? "Wake-on-LAN failed" : error));
    }
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "ok", JS_NewBool(ctx, 1));
    JS_SetPropertyStr(ctx, obj, "bytes", JS_NewInt32(ctx, static_cast<int32_t>(res.bytes)));
    JS_SetPropertyStr(ctx, obj, "mac", JS_NewString(ctx, res.mac.c_str()));
    JS_SetPropertyStr(ctx, obj, "target", JS_NewString(ctx, res.target.c_str()));
    return obj;
}

JSValue QuickJsApi::netInterfaces(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    JSValue arr = JS_NewArray(ctx);
    auto* self = impl(ctx);
    if (!self || !self->hasPermission("net.wol")) return arr;
    const auto list = listLocalInterfaces();
    uint32_t i = 0;
    for (const auto& it : list) {
        JSValue obj = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, obj, "address", JS_NewString(ctx, it.address.c_str()));
        JS_SetPropertyStr(ctx, obj, "netmask", JS_NewString(ctx, it.netmask.c_str()));
        JS_SetPropertyStr(ctx, obj, "broadcast", JS_NewString(ctx, it.broadcast.c_str()));
        JS_SetPropertyStr(ctx, obj, "prefix", JS_NewInt32(ctx, it.prefix));
        JS_SetPropertyUint32(ctx, arr, i++, obj);
    }
    return arr;
}

// ---------------------------------------------------------------------------
// QuickJsApi:: SSH
// ---------------------------------------------------------------------------

JSValue QuickJsApi::sshKeys(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    auto* self = impl(ctx); JSValue arr = JS_NewArray(ctx); if (!self) return arr;
    if (!self->hasPermission("ssh.connect")) return arr;
    auto list = self->ssh.listKeys();
    uint32_t i = 0;
    for (auto& k : list) {
        JS_SetPropertyUint32(ctx, arr, i++, JS_NewString(ctx, k.id.c_str()));
    }
    return arr;
}

JSValue QuickJsApi::sshConnect(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx); if (!self) return JS_ThrowInternalError(ctx, "SSH runtime unavailable");
    if (!self->hasPermission("ssh.connect")) {
        JSValue f[2]={JS_UNDEFINED,JS_UNDEFINED}; JSValue p=JS_NewPromiseCapability(ctx,f); JSValue err=makeJsError(ctx,"PermissionError","permission 'ssh.connect' absente de l'en-tete tuxedo:permissions");
        JSValue r=JS_Call(ctx,f[1],JS_UNDEFINED,1,&err); JS_FreeValue(ctx,r); JS_FreeValue(ctx,err); JS_FreeValue(ctx,f[0]); JS_FreeValue(ctx,f[1]);
        self->dispatchEvent("error", errorPayload("permission 'ssh.connect' absente", "ssh")); return p;
    }
    std::string host, user, password, keyId, knownHost = "tofu"; int port = 22; int timeoutMs = 15000;
    if (argc >= 1 && JS_IsObject(argv[0])) {
        JSValue v;
        v=JS_GetPropertyStr(ctx,argv[0],"host"); if(JS_IsString(v)) host=toCString(ctx,v); JS_FreeValue(ctx,v);
        v=JS_GetPropertyStr(ctx,argv[0],"port"); if(JS_IsNumber(v)){int32_t n=22; JS_ToInt32(ctx,&n,v); port=n;} JS_FreeValue(ctx,v);
        v=JS_GetPropertyStr(ctx,argv[0],"user"); if(JS_IsString(v)) user=toCString(ctx,v); JS_FreeValue(ctx,v);
        v=JS_GetPropertyStr(ctx,argv[0],"password"); if(JS_IsString(v)) password=toCString(ctx,v); JS_FreeValue(ctx,v);
        v=JS_GetPropertyStr(ctx,argv[0],"passphrase"); if(JS_IsString(v) && password.empty()) password=toCString(ctx,v); JS_FreeValue(ctx,v); // passphrase clé privée
        v=JS_GetPropertyStr(ctx,argv[0],"keyId"); if(JS_IsString(v)) keyId=toCString(ctx,v); JS_FreeValue(ctx,v);
        v=JS_GetPropertyStr(ctx,argv[0],"key"); if(JS_IsString(v) && keyId.empty()) keyId=toCString(ctx,v); JS_FreeValue(ctx,v); // alias
        // Host key policy:
        // - knownHost: "strict" | "tofu" | "ignore"/"no"/"off"/"insecure" (comme StrictHostKeyChecking=no)
        // - strictHostKeyChecking: false => ignore ; "no"/"accept-new" => tofu ; "yes" => strict
        v=JS_GetPropertyStr(ctx,argv[0],"knownHost"); if(JS_IsString(v)) knownHost=toCString(ctx,v); JS_FreeValue(ctx,v);
        v=JS_GetPropertyStr(ctx,argv[0],"hostKeyPolicy"); if(JS_IsString(v)) knownHost=toCString(ctx,v); JS_FreeValue(ctx,v);
        v=JS_GetPropertyStr(ctx,argv[0],"strictHostKeyChecking");
        if (JS_IsBool(v)) { if (!JS_ToBool(ctx, v)) knownHost = "ignore"; else if (knownHost.empty()) knownHost = "strict"; }
        else if (JS_IsString(v)) {
            std::string sv = toCString(ctx, v);
            if (sv == "no" || sv == "off" || sv == "false") knownHost = "ignore";
            else if (sv == "accept-new" || sv == "tofu") knownHost = "tofu";
            else if (sv == "yes" || sv == "strict" || sv == "true") knownHost = "strict";
        }
        JS_FreeValue(ctx, v);
        v=JS_GetPropertyStr(ctx,argv[0],"timeoutMs"); if(JS_IsNumber(v)){ int64_t t=15000; JS_ToInt64(ctx,&t,v); timeoutMs=(int)t; } JS_FreeValue(ctx,v);
        v=JS_GetPropertyStr(ctx,argv[0],"timeout"); if(JS_IsNumber(v)){ int64_t t=timeoutMs; JS_ToInt64(ctx,&t,v); timeoutMs=(int)t; } JS_FreeValue(ctx,v);
        v=JS_GetPropertyStr(ctx,argv[0],"timeOutMs"); if(JS_IsNumber(v)){ int64_t t=timeoutMs; JS_ToInt64(ctx,&t,v); timeoutMs=(int)t; } JS_FreeValue(ctx,v);
    } else {
        // Compat minimal: connect("host", {user,...}) pas supporté sans host explicite; exiger un objet.
    }
    // Normalisation politique
    if (knownHost == "no" || knownHost == "off" || knownHost == "false" || knownHost == "insecure" || knownHost == "none") knownHost = "ignore";
    else if (knownHost == "yes" || knownHost == "true") knownHost = "strict";
    else if (knownHost.empty()) knownHost = "tofu";
    else if (knownHost != "strict" && knownHost != "tofu" && knownHost != "ignore") knownHost = "tofu";
    if (timeoutMs < 1000) timeoutMs = 1000;
    if (timeoutMs > 600000) timeoutMs = 600000;

    std::string errName, errMsg; const int reqId = self->nextReqId++;
    const std::string connId = self->ssh.connect(host, port, user, password, keyId, reqId, errName, errMsg, knownHost, timeoutMs);
    if (connId.empty()) {
        JSValue f[2]={JS_UNDEFINED,JS_UNDEFINED}; JSValue p=JS_NewPromiseCapability(ctx,f); JSValue err=makeJsError(ctx, errName.empty()?"SshError":errName, errMsg.empty()?"Connexion impossible":errMsg);
        JSValue r=JS_Call(ctx,f[1],JS_UNDEFINED,1,&err); JS_FreeValue(ctx,r); JS_FreeValue(ctx,err); JS_FreeValue(ctx,f[0]); JS_FreeValue(ctx,f[1]);
        self->dispatchEvent("error", errorPayload(errMsg, "ssh")); return p;
    }
    return self->makePromise(reqId, "connect", connId);
}

JSValue QuickJsApi::sshAttach(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* self = impl(ctx); if (!self) return JS_UNDEFINED;
    if (argc < 1 || JS_IsNull(argv[0]) || JS_IsUndefined(argv[0])) { self->attachedShellId.clear(); return JS_UNDEFINED; }
    if (JS_IsObject(argv[0])) self->attachedShellId = getStrProp(ctx, argv[0], "id");
    return JS_UNDEFINED;
}

JSValue QuickJsApi::sshDetach(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    auto* self = impl(ctx); if (self) self->attachedShellId.clear(); return JS_UNDEFINED;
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

void QuickJsRuntime::addPermissions(const std::vector<std::string>& perms) {
    for (const auto& p : perms) {
        if (std::find(impl_->extraPermissions.begin(), impl_->extraPermissions.end(), p) == impl_->extraPermissions.end())
            impl_->extraPermissions.push_back(p);
    }
}
void QuickJsRuntime::setPermissions(const std::vector<std::string>& perms) { impl_->extraPermissions = perms; }
void QuickJsRuntime::setStartupFunction(const std::string& name) { impl_->startupFunction = name; }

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

bool QuickJsRuntime::evalCommand(const std::string& source, std::string& error) {
    if (!impl_->ctx) { error = "JS context not initialized"; return false; }
    JSValue value = JS_Eval(impl_->ctx, source.c_str(), source.size(), "<debug>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(value)) {
        error = impl_->takeException();
        JS_FreeValue(impl_->ctx, value);
        return false;
    }
    JS_FreeValue(impl_->ctx, value);
    JSContext* jobCtx = nullptr;
    int status;
    while ((status = JS_ExecutePendingJob(impl_->rt, &jobCtx)) != 0) {
        if (status < 0) {
            std::string message = jobCtx ? toCString(jobCtx, JS_GetException(jobCtx)) : std::string("promise rejection");
            log("error", "promise: " + message);
        }
    }
    return true;
}

void QuickJsRuntime::pump() { impl_->pump(); }

void QuickJsRuntime::setViewport(int width, int height) { impl_->setViewport(width, height); }
SshService& QuickJsRuntime::ssh() { return impl_->ssh; }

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












