#pragma once
#include "core/UiStore.h"
#include <functional>
#include <map>
#include <string>
#include <vector>

struct JSRuntime;
struct JSContext;
struct JSValue;

namespace sm {

// QuickJS host for TuxedoJS. One instance owns one JSRuntime/JSContext and must
// be used from a single thread (the FLTK main thread on PC).
class QuickJsRuntime : public HandlerRunner {
public:
    explicit QuickJsRuntime(UiStore& store);
    ~QuickJsRuntime() override;

    bool init(std::string& error);
    bool evalFile(const std::string& path, std::string& error);
    bool evalSource(const std::string& source, const std::string& filename, std::string& error);
    void pump();
    void setViewport(int width, int height);
    void requestExit() { exitRequested_ = true; }

    // HandlerRunner
    JsonValue run(const Handler& handler,
                  const std::string& screenId,
                  const std::string& widgetId,
                  const JsonObjectOrdered& event,
                  const JsonObjectOrdered& values,
                  JsonObjectOrdered& state,
                  bool& prevented,
                  bool& stopped) override;
    void log(const std::string& level, const std::string& message) override;
    void emit(const std::string& screenId, const std::string& widgetId,
              const std::string& name, const JsonValue& data) override;
    void send(const std::string& text, bool newline) override;
    void script(const std::string& data) override;
    void error(const std::string& message) override;

    std::function<void(const std::string& level, const std::string& message)> onLog;
    std::function<void(const std::string& message)> onError;
    std::function<void(const std::string& text, bool newline)> onSend;
    std::function<void(const std::string& data)> onScript;
    std::function<void()> onExit;

    bool exitRequested() const { return exitRequested_; }

private:
    struct Timer {
        int id = 0;
        JSValue fn{};
        long long due = 0;
        long long interval = 0;
        bool repeating = false;
        bool used = false;
    };

    UiStore& store_;
    JSRuntime* rt_ = nullptr;
    JSContext* ctx_ = nullptr;
    std::map<std::string, std::vector<JSValue>> listeners_;
    std::vector<Timer> timers_;
    int nextTimerId_ = 1;
    long long deadline_ = 0;
    bool exitRequested_ = false;
    bool initialized_ = false;

    bool installApi(std::string& error);
    bool evalInternal(const std::string& source, const std::string& filename,
                      JSValue* result, std::string& error);
    bool callMain(std::string& error);
    std::string captureException();
    void emitLocal(const std::string& screenId, const std::string& widgetId,
                   const std::string& name, const JsonValue& data);
    void fireTimers();
    void updatePlatform();
    bool runBudget(long long budgetMs, const std::function<void()>& body, std::string& error);

    friend struct QuickJsApi;
};

} // namespace sm
