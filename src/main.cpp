#include "core/UiStore.h"
#include "core/QuickJsRuntime.h"
#include "ui/WidgetRender.h"
#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Scroll.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <string>
#include <iostream>
#include <fstream>
#include <sstream>

using namespace sm;

static UiStore g_uiStore(false);
static QuickJsRuntime* g_runtime = nullptr;
static Fl_Double_Window* g_window = nullptr;
static Fl_Multiline_Output* g_logBox = nullptr;
static Fl_Scroll* g_scroll = nullptr;
static Fl_Group* g_content = nullptr;
static long long g_renderedVersion = -1;

static void appendLog(const std::string& level, const std::string& message) {
    if (!g_logBox) return;
    std::string line = "[" + level + "] " + message + "\n";
    g_logBox->insert(line.c_str());
    g_logBox->insert_position(static_cast<int>(g_logBox->size()));
}

static void rebuildUi() {
    if (!g_scroll || !g_content) return;
    const int scrollH = g_scroll->h();
    auto focus = ui::focusedWidgetId();
    // Évite un focus FLTK pendant vers un widget détruit.
    if (Fl::focus()) Fl::focus(nullptr);

    ui::clearFocusMap();
    g_content->clear();
    g_content->begin();

    auto screens = g_uiStore.snapshot();
    auto stored = g_uiStore.rawValues();
    int y = g_content->y() + 8;
    int x = g_content->x() + 8;
    int W = std::max(200, g_content->w() - 16);

    if (screens.empty()) {
        auto* empty = new Fl_Box(x, y, W, 28, "Aucun ecran. Chargez un script qui appelle tux.render(...).");
        empty->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
        y += 36;
    } else {
        for (size_t i = 0; i < screens.size(); ++i) {
            if (i > 0) {
                auto* sep = new Fl_Box(x, y, W, 2);
                sep->box(FL_FLAT_BOX);
                sep->color(FL_DARK2);
                y += 10;
            }
            y += ui::renderScreen(g_content, screens[i], x, y, W,
                [](const std::string& screenId, const std::string& widgetId) {
                    g_uiStore.click(screenId, widgetId);
                },
                [](const std::string& screenId, const std::string& widgetId,
                   const std::string& value, bool commit) {
                    g_uiStore.setValue(screenId, widgetId, value, commit);
                }, stored);
            y += 8;
        }
    }

    g_content->end();
    g_content->size(g_content->w(), std::max(scrollH, y - g_content->y() + 8));
    g_scroll->init_sizes();
    ui::restoreFocus(focus.first, focus.second);
    g_scroll->redraw();
    if (g_window) g_window->redraw();
}

static int runHeadless(const char* scriptPath) {
    UiStore store(false);
    QuickJsRuntime runtime(store);
    runtime.onLog = [](const std::string& level, const std::string& message) {
        std::cout << "[" << level << "] " << message << std::endl;
    };
    runtime.onError = [](const std::string& message) {
        std::cerr << "error: " << message << std::endl;
    };
    std::string error;
    if (!runtime.init(error)) {
        std::cerr << "init failed: " << error << std::endl;
        return 3;
    }
    store.setRunner(&runtime);
    if (!runtime.evalFile(scriptPath, error)) {
        std::cerr << "script failed: " << error << std::endl;
        store.setRunner(nullptr);
        return 2;
    }
    runtime.pump();
    store.setRunner(nullptr);
    return 0;
}

static std::string g_currentScript;
static std::string g_pendingScript;

static bool loadAndRunScript(const std::string& path) {
    if (!g_runtime) return false;
    std::string err;
    // Nettoie les écrans existants (unmount dans l'ancien contexte).
    for (auto& id : g_uiStore.screenIds()) g_uiStore.clear(id);
    // Nouveau contexte JS : évite les redéclarations (const/let) et l'état
    // résiduel quand on recharge un script.
    if (!g_runtime->reset(err)) {
        g_uiStore.log("error", "reset JS: " + err);
        return false;
    }
    g_uiStore.log("info", "Chargement: " + path);
    if (!g_runtime->evalFile(path, err)) {
        g_uiStore.log("error", err);
        return false;
    }
    g_currentScript = path;
    return true;
}

int main(int argc, char** argv) {
    if (argc > 2 && std::string(argv[1]) == "--check") {
        return runHeadless(argv[2]);
    }

    Fl::scheme("gtk+");
    auto* window = new Fl_Double_Window(980, 700, "TuxedoJS for PC");
    g_window = window;

    auto* title = new Fl_Box(10, 10, 960, 28, "TuxedoJS for PC - QuickJS + FLTK");
    title->labelfont(FL_HELVETICA_BOLD);
    title->labelsize(16);

    auto* loadButton = new Fl_Button(10, 42, 130, 28, "Load && Run");
    auto* reloadButton = new Fl_Button(150, 42, 130, 28, "Reload");

    g_scroll = new Fl_Scroll(10, 78, 960, 360);
    g_scroll->box(FL_DOWN_BOX);
    g_scroll->begin();
    g_content = new Fl_Group(g_scroll->x() + 2, g_scroll->y() + 2, g_scroll->w() - 24, 2000);
    g_content->end();
    g_scroll->end();

    g_logBox = new Fl_Multiline_Output(10, 455, 960, 235, "Logs");
    g_logBox->align(FL_ALIGN_TOP_LEFT);
    g_logBox->box(FL_DOWN_BOX);
    g_logBox->textsize(12);

    loadButton->callback([](Fl_Widget*, void*) {
        Fl_Native_File_Chooser chooser;
        chooser.title("Charger un script TuxedoJS");
        chooser.type(Fl_Native_File_Chooser::BROWSE_FILE);
        chooser.filter("Scripts JS\t*.js\nTous\t*.*");
        if (chooser.show() == 0 && chooser.filename()) {
            g_pendingScript = chooser.filename();
        }
    });
    reloadButton->callback([](Fl_Widget*, void*) {
        if (g_currentScript.empty()) { g_uiStore.log("info", "Aucun script a recharger."); return; }
        g_pendingScript = g_currentScript;
    });

    window->end();
    window->resizable(g_scroll);
    window->size_range(640, 420);
    // Ne pas passer argc/argv à FLTK : le chemin du script serait interprété
    // comme une option FLTK inconnue et afficherait la boîte d'options.
    window->show();

    std::string initErr;
    g_runtime = new QuickJsRuntime(g_uiStore);
    g_runtime->onLog = [](const std::string& level, const std::string& message) { appendLog(level, message); };
    g_runtime->onError = [](const std::string& message) { appendLog("error", message); };
    g_runtime->onExit = []() { if (g_window) g_window->hide(); };
    if (!g_runtime->init(initErr)) {
        std::cerr << "Failed to initialize QuickJS runtime: " << initErr << std::endl;
        delete g_runtime; g_runtime = nullptr; delete window; return 1;
    }
    g_uiStore.setRunner(g_runtime);

    auto notifyResize = [&]() {
        int w = g_scroll ? g_scroll->w() : window->w();
        int h = g_scroll ? g_scroll->h() : window->h();
        g_uiStore.setViewport(w, h);
        if (g_runtime) g_runtime->setViewport(w, h);
    };
    notifyResize();

    if (argc > 1) {
        g_pendingScript = argv[1];
    } else {
        g_uiStore.log("info", "TuxedoJS pret. Passez un script en argument ou utilisez Load & Run.");
    }

    int lastW = window->w(), lastH = window->h();
    g_uiStore.consumeDirty();
    rebuildUi();
    g_renderedVersion = g_uiStore.version();

    while (g_window && g_window->visible()) {
        Fl::wait(0.05);
        if (!g_pendingScript.empty()) {
            std::string path = g_pendingScript;
            g_pendingScript.clear();
            loadAndRunScript(path);
        }
        if (g_runtime) g_runtime->pump();
        if (g_window->w() != lastW || g_window->h() != lastH) {
            lastW = g_window->w(); lastH = g_window->h();
            notifyResize();
            g_uiStore.render();
        }
        if (g_uiStore.version() != g_renderedVersion) {
            g_uiStore.consumeDirty();
            rebuildUi();
            g_renderedVersion = g_uiStore.version();
        }
    }

    g_uiStore.setRunner(nullptr);
    delete g_runtime;
    g_runtime = nullptr;
    delete window;
    g_window = nullptr;
    return 0;
}










