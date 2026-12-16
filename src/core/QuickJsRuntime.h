#pragma once
#include "core/UiStore.h"
#include "ssh/SshService.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sm {

struct QuickJsApi;

// QuickJS host for TuxedoJS. One instance owns one JSRuntime/JSContext and must
// be used from a single thread (the FLTK main thread on PC).
//
// L'implÃ©mentation est masquÃ©e (pimpl) : les en-tÃªtes QuickJS restent confinÃ©s
// au fichier .cpp, ce qui permet de compiler le reste de l'application (et
// notamment Visual Studio) sans exposer les extensions C de QuickJS.
class QuickJsRuntime : public HandlerRunner {
public:
    explicit QuickJsRuntime(UiStore& store);
    ~QuickJsRuntime() override;

    bool init(std::string& error);
    // Réinitialise le contexte JS (nouveau JSContext) tout en conservant le
    // JSRuntime. Permet de recharger un script proprement (plus de globals /
    // timers / handlers résiduels d'un script précédent).
    bool reset(std::string& error);
    bool installApi(std::string& error);

    // Permissions supplémentaires accordées par le magasin (union avec l'en-tête du script).
    void addPermissions(const std::vector<std::string>& perms);
    void setPermissions(const std::vector<std::string>& perms);
    // Nom de la fonction de démarrage (vide => "main" si présente).
    void setStartupFunction(const std::string& name);

    bool evalFile(const std::string& path, std::string& error);
    bool evalSource(const std::string& source, const std::string& filename, std::string& error);
    // Évalue du code dans le contexte courant sans appeler la fonction de démarrage.
    bool evalCommand(const std::string& source, std::string& error);

    void pump();
    void setViewport(int width, int height);
    void requestExit(int code = 0);

    bool exitRequested() const;
    int exitCode() const;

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
    std::function<void()> onClearLog;
    std::function<void(const std::string& text, bool newline)> onSend;
    std::function<void(const std::string& data)> onScript;
    std::function<void()> onExit;

    SshService& ssh();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;

    friend struct QuickJsApi;
};

} // namespace sm

