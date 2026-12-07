#pragma once
#include "core/Json.h"
#include "core/Widgets.h"
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace sm {

// Interface implemented by the JavaScript host. UiStore never touches QuickJS
// directly: it only asks the runner to execute one handler and apply the result.
class HandlerRunner {
public:
    virtual ~HandlerRunner() = default;
    // Executes one handler. `state` is a mutable copy merged back after the call.
    // `prevented` / `stopped` implement ctx.preventDefault() / stopPropagation().
    virtual JsonValue run(const Handler& handler,
                          const std::string& screenId,
                          const std::string& widgetId,
                          const JsonObjectOrdered& event,
                          const JsonObjectOrdered& values,
                          JsonObjectOrdered& state,
                          bool& prevented,
                          bool& stopped) = 0;

    virtual void log(const std::string& level, const std::string& message) = 0;
    virtual void emit(const std::string& screenId, const std::string& widgetId,
                      const std::string& name, const JsonValue& data) = 0;
    virtual void send(const std::string& text, bool newline) = 0;
    virtual void script(const std::string& data) = 0;
    virtual void error(const std::string& message) = 0;
};

// Local TuxedoUI document store. It keeps screens, values, state and handles,
// and produces rendered snapshots for FLTK. No terminal / stream parser here.
class UiStore {
public:
    explicit UiStore(bool json5 = false);

    void setRunner(HandlerRunner* runner) { runner_ = runner; }
    bool json5() const { return json5_; }
    void setJson5(bool enabled) { json5_ = enabled; }

    // Diagnostics : transmis au HandlerRunner lorsqu'il est installÃ©, sinon
    // Ã©crits sur la sortie d'erreur. UtilisÃ©s par l'IHM et par le runtime JS.
    void log(const std::string& level, const std::string& message);
    void script(const std::string& data);

    void setViewport(int width, int height);
    Viewport viewport() const;

    // Applies a document (strict semantics of TuxedoUI protocol v1).
    bool apply(const JsonObjectOrdered& document, std::string& error);
    bool applyJson(const std::string& text, bool json5, std::string& error);

    // Applies a patch. mode defaults to "update" for ctx.update/tux.update.
    bool update(const std::string& screenId, const JsonObjectOrdered& patch,
                std::string& error, const std::string* forcedMode = nullptr);

    bool setWidget(const std::string& screenId, const std::string& widgetId,
                   const JsonObjectOrdered& patch, std::string& error);

    void render(const std::string& screenId = {});
    void clear(const std::string& screenId);

    std::vector<std::string> screenIds() const;
    const Screen* find(const std::string& id) const;
    JsonObjectOrdered* state(const std::string& id);
    void mergeState(const std::string& id, const JsonObjectOrdered& state);

    std::vector<Screen> snapshot() const;
    JsonValue values(const std::string& screenId) const;
    JsonValue allValues() const;
    std::map<std::string, std::string> rawValues() const;

    void setValue(const std::string& screenId, const std::string& widgetId,
                  const std::string& value, bool commit);
    void focusEvent(const std::string& screenId, const std::string& widgetId, bool focused);
    void submit(const std::string& screenId);
    void click(const std::string& screenId, const std::string& widgetId);

    bool consumeDirty();
    long long version() const;

    // Dispatches one event to element handlers, then document handlers.
    void dispatch(const std::string& screenId, const std::string& type,
                  const std::string& widgetId, const JsonValue& value);

private:
    mutable std::mutex mtx_;
    std::vector<std::string> order_;
    std::map<std::string, Screen> screens_;
    std::map<std::string, std::string> values_;
    Viewport viewport_;
    bool json5_ = false;
    bool dirty_ = true;
    long long version_ = 0;
    HandlerRunner* runner_ = nullptr;

    Screen* findMut(const std::string& id);
    void putScreen(Screen screen, bool isNew);
    void removeScreen(const std::string& id);
    void clearValues(const std::string& id);
    void syncDefaults(const std::string& id);
    JsonValue screenValues(const Screen& screen) const;

    static const Widget* findWidget(const Screen& screen, const std::string& id);
    static bool matches(const std::string& selector, const Widget* widget, const Screen& screen);
    static void interpolateWidget(const WidgetPtr& widget, const JsonObjectOrdered& state,
                                  const JsonObjectOrdered& values, const JsonObjectOrdered& event);
    static Screen renderScreen(const Screen& screen, const JsonObjectOrdered& state,
                               const JsonValue& values, const std::string& breakpoint);
    static JsonValue* findWidgetDocument(JsonValue& root, const std::string& id);
};

} // namespace sm

