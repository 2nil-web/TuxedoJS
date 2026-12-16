#include "core/UiStore.h"
#include "core/QuickJsRuntime.h"
#include "core/Version.h"
#include "data/ScriptStore.h"
#include "ui/WidgetRender.h"
#include "ui/AppIcon.h"
#include "ui/Cli.h"
#include "i18n/I18n.h"

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Scroll.H>
#include <FL/Fl_Hold_Browser.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Output.H>
#include <FL/Fl_Multiline_Output.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/Fl_Text_Display.H>
#include <FL/Fl_Text_Buffer.H>
#include <FL/Fl_Image.H>
#include <FL/Fl_PNG_Image.H>
#include <FL/fl_ask.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <vector>

using namespace sm;
namespace fs = std::filesystem;

static ScriptStore g_store;
static TuxJsSettings g_settings;
static Fl_Color g_bg = fl_rgb_color(0xee, 0xee, 0xee);

static void applyLang(const std::string& lang) {
    tuxjs::i18n::setLanguage(lang.empty() ? "system" : lang.c_str());
}

static int textWidth(const char* s, int font = FL_HELVETICA, int size = FL_NORMAL_SIZE) {
    fl_font(font, size);
    int w = 0, h = 0; fl_measure(s ? s : "", w, h, 0); return w;
}
static int fitButtonW(const char* label, int minW = 90) {
    return std::max(minW, textWidth(label) + 24);
}


static Fl_RGB_Image* loadIconSized(const std::string& iconName, const ScriptStore& store, int size=32) {
    if (iconName.empty()) return nullptr;
    std::vector<std::string> exts = {".png", ".PNG"};
    for (auto& ext : exts) {
        fs::path p = fs::path(store.iconsDir()) / (iconName + ext);
        std::error_code ec;
        if (!fs::exists(p, ec)) continue;
        Fl_PNG_Image png(p.string().c_str());
        if (png.fail()) continue;
        // Make an owned RGB copy (Fl_PNG_Image derives from Fl_RGB_Image).
        Fl_RGB_Image* rgb = static_cast<Fl_RGB_Image*>(png.copy());
        if (!rgb) continue;
        if (rgb->w() != size || rgb->h() != size) {
            Fl_Image* scaled = rgb->copy(size, size);
            delete rgb;
            rgb = dynamic_cast<Fl_RGB_Image*>(scaled);
            if (!rgb) {
                // Fall back: keep original RGB image, let FLTK scale.
                Fl_RGB_Image* orig = static_cast<Fl_RGB_Image*>(png.copy());
                if (orig) orig->scale(size, size);
                delete scaled;
                return orig;
            }
        }
        return rgb;
    }
    return nullptr;
}

// ---------------- Script dialog ----------------
class ScriptDialog {
public:
    ScriptStore& store;
    ScriptRecord rec;
    bool ok = false;
    std::unique_ptr<Fl_Double_Window> win;
    Fl_Input *nameIn=nullptr,*pathIn=nullptr,*startupIn=nullptr,*keyOut=nullptr,*iconOut=nullptr;
    Fl_Choice* colorCh=nullptr;
    std::vector<Fl_Check_Button*> permChecks;
    std::vector<std::string> permNames;
    std::string importedKeyFile;
    std::string importedKeyLabel;
    std::string selectedIcon;

    ScriptDialog(ScriptStore& s, const ScriptRecord& r): store(s), rec(r) {
        importedKeyFile = rec.keyFile; importedKeyLabel = rec.keyFile.empty() ? rec.keyLabel : rec.keyFile; selectedIcon = rec.icon;
    }

    void setSelectedIcon(const std::string& name) {
        selectedIcon = name;
        if (iconOut) iconOut->value(selectedIcon.empty() ? _("(none)") : selectedIcon.c_str());
    }

    static void browseCb(Fl_Widget*, void* v) {
        auto* self=(ScriptDialog*)v;
        Fl_Native_File_Chooser fc; fc.title(_("Script file")); fc.type(Fl_Native_File_Chooser::BROWSE_FILE); fc.filter("JavaScript\t*.js\nAll files\t*");
        if (fc.show() == 0 && fc.filename()) self->pathIn->value(fc.filename());
    }
    static void importKeyCb(Fl_Widget*, void* v) {
        auto* self=(ScriptDialog*)v;
        Fl_Native_File_Chooser fc; fc.title(_("Import key")); fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
        if (fc.show() == 0 && fc.filename()) {
            try {
                auto chk = self->store.checkKeyImport(fc.filename());
                std::string chosen = chk.suggestedName;
                bool reuse = false;
                if (chk.exists && chk.sameContent) {
                    std::string msg = std::string("Une clé nommée \"") + chk.baseName + "\" existe déjà dans le keystore avec le même contenu.\n\nRéutiliser la clé déjà présente ?\n(Annuler pour revenir et importer une autre clé.)";
                    int r = fl_choice("%s", _("Annuler"), _("Réutiliser"), nullptr, msg.c_str());
                    if (r != 1) return; // cancel/back
                    reuse = true;
                    chosen = chk.baseName;
                } else if (chk.exists && !chk.sameContent) {
                    std::string msg = std::string("Une clé nommée \"") + chk.baseName + "\" existe déjà dans le keystore mais son contenu est différent.\n\nImporter sous le nom :\n" + chk.suggestedName + "\n\n(OK pour importer avec ce nom, Annuler pour revenir.)";
                    const char* input = fl_input(msg.c_str(), chk.suggestedName.c_str());
                    if (!input) return; // cancel
                    chosen = input;
                    reuse = false;
                }
                auto res = self->store.commitKeyImport(fc.filename(), chosen, reuse);
                self->importedKeyFile = res.name; self->importedKeyLabel = res.label;
                self->keyOut->value(self->importedKeyFile.c_str());
            } catch (const std::exception& e) { fl_alert("%s", e.what()); }
        }
    }
    static void clearKeyCb(Fl_Widget*, void* v) {
        auto* self=(ScriptDialog*)v; self->importedKeyFile.clear(); self->importedKeyLabel.clear(); self->keyOut->value(_("No key"));
    }
    static void pickIconCb(Fl_Widget*, void* v) {
        auto* self=(ScriptDialog*)v;
        std::vector<std::string> names = self->store.listIcons();
        std::vector<std::unique_ptr<Fl_Image>> imgs;
        int W = 460, H = 440;
        Fl_Double_Window dlg(W,H,_("Icon"));
        dlg.color(g_bg);
        Fl_Hold_Browser list(10,20,W-20,H-90,_("Icon"));
        list.align(FL_ALIGN_TOP_LEFT);
        list.add(_("(none)"));
        for (auto& n : names) {
            list.add(n.c_str());
            Fl_Image* img = loadIconSized(n, self->store, 32);
            if (img) { list.icon(list.size(), img); imgs.emplace_back(img); }
        }
        int sel = 1;
        if (!self->selectedIcon.empty()) {
            for (size_t i=0;i<names.size();i++) if (names[i] == self->selectedIcon) { sel = (int)i+2; break; }
        }
        list.value(sel);

        int by = H-50;
        int bw = fitButtonW(_("Browse..."));
        int bwOk = fitButtonW(_("OK"));
        int bwCancel = fitButtonW(_("Cancel"));
        Fl_Button bBrowse(10, by, bw, 30, _("Browse..."));
        Fl_Button bOk(W-10-bwCancel-10-bwOk, by, bwOk, 30, _("OK"));
        Fl_Button bCancel(W-10-bwCancel, by, bwCancel, 30, _("Cancel"));
        bool picked=false;
        struct Ctx { ScriptDialog* self; Fl_Hold_Browser* list; std::vector<std::string>* names; bool* picked; Fl_Double_Window* dlg; std::vector<std::unique_ptr<Fl_Image>>* imgs; } ctx{self,&list,&names,&picked,&dlg,&imgs};
        bBrowse.callback([](Fl_Widget*, void* vv){
            auto* c = static_cast<Ctx*>(vv);
            Fl_Native_File_Chooser fc; fc.title(_("Icon")); fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
            fc.filter("Images PNG\t*.png\n");
            if (fc.show() == 0 && fc.filename()) {
                try {
                    std::string nm = c->self->store.importIconFile(fc.filename());
                    c->imgs->clear();
                    c->list->clear();
                    c->list->add(_("(none)"));
                    *c->names = c->self->store.listIcons();
                    int pick = 1;
                    for (size_t i=0;i<c->names->size();i++) {
                        c->list->add((*c->names)[i].c_str());
                        Fl_Image* img = loadIconSized((*c->names)[i], c->self->store, 32);
                        if (img) { c->list->icon(c->list->size(), img); c->imgs->emplace_back(img); }
                        if ((*c->names)[i] == nm) pick = (int)i+2;
                    }
                    c->list->value(pick);
                    c->dlg->redraw();
                } catch (const std::exception& e) { fl_alert("%s", e.what()); }
            }
        }, &ctx);
        bOk.callback([](Fl_Widget*, void* vv){ auto* c=static_cast<Ctx*>(vv); *c->picked=true; c->dlg->hide(); }, &ctx);
        bCancel.callback([](Fl_Widget*, void* vv){ auto* c=static_cast<Ctx*>(vv); *c->picked=false; c->dlg->hide(); }, &ctx);
        dlg.end(); dlg.set_modal();
        dlg.show();
        while (dlg.shown()) Fl::wait();
        if (picked) {
            int v = list.value();
            if (v <= 1) self->setSelectedIcon("");
            else {
                const char* t = list.text(v);
                self->setSelectedIcon(t ? t : "");
            }
        }
    }
    static void saveCb(Fl_Widget*, void* v) {
        auto* self=(ScriptDialog*)v;
        self->rec.name = self->nameIn->value() ? self->nameIn->value() : "";
        self->rec.scriptPath = self->pathIn->value() ? self->pathIn->value() : "";
        self->rec.startupFunction = self->startupIn->value() ? self->startupIn->value() : "";
        self->rec.icon = self->selectedIcon;
        self->rec.iconColor = self->colorCh->value() - 1;
        self->rec.keyFile = self->importedKeyFile;
        self->rec.keyLabel = self->importedKeyLabel;
        self->rec.permissions.clear();
        for (size_t i=0;i<self->permChecks.size();i++) if (self->permChecks[i]->value()) self->rec.permissions.push_back(self->permNames[i]);
        if (self->rec.name.empty()) { fl_alert("%s", _("Missing script name")); return; }
        if (self->rec.scriptPath.empty()) { fl_alert("%s", _("Missing script path")); return; }
        try {
            // Importe/copie le script dans le magasin (idempotent si dÃ©jÃ  dedans).
            self->rec.scriptPath = self->store.importScriptFile(self->rec.scriptPath);
        } catch (const std::exception& e) { fl_alert("%s", e.what()); return; }
        self->ok = true; self->win->hide();
    }
    static void cancelCb(Fl_Widget*, void* v) { auto* self=(ScriptDialog*)v; self->ok=false; self->win->hide(); }

    bool showModal() {
        const char* labels[] = {_("Name"), _("Script path"), _("Key file"), _("Startup function"), _("Icon"), _("Color"), _("Permissions")};
        int labelW = 110;
        for (auto* l : labels) labelW = std::max(labelW, textWidth(l) + 18);
        int W = std::max(760, labelW + 620);
        int x = 16 + labelW;
        int fieldW = W - x - 20;
        int y = 20, h = 28, gap = 10;

        win = std::make_unique<Fl_Double_Window>(W, 580, _("Script"));
        win->color(g_bg);

        nameIn = new Fl_Input(x,y,fieldW,h, _("Name")); nameIn->value(rec.name.c_str()); y+=h+gap;

        int browseW = fitButtonW(_("Browse..."));
        pathIn = new Fl_Input(x,y,fieldW - browseW - 10,h, _("Script path")); pathIn->value(rec.scriptPath.c_str());
        auto* browse = new Fl_Button(x+fieldW-browseW,y,browseW,h,_("Browse...")); browse->callback(browseCb,this); y+=h+gap;

        int importW = fitButtonW(_("Import key"));
        int delW = fitButtonW(_("Delete"));
        keyOut = new Fl_Output(x,y,fieldW - importW - delW - 20,h, _("Key file"));
        keyOut->value(rec.keyLabel.empty()?_("No key"):rec.keyLabel.c_str());
        auto* importKey = new Fl_Button(x+fieldW-importW-delW-10,y,importW,h,_("Import key")); importKey->callback(importKeyCb,this);
        auto* clearKey = new Fl_Button(x+fieldW-delW,y,delW,h,_("Delete")); clearKey->callback(clearKeyCb,this); y+=h+gap;

        startupIn = new Fl_Input(x,y,fieldW,h, _("Startup function")); startupIn->value(rec.startupFunction.c_str()); y+=h+gap;

        int pickIconW = fitButtonW(_("Browse..."));
        iconOut = new Fl_Output(x, y, fieldW - pickIconW - 10, h, _("Icon"));
        iconOut->value(selectedIcon.empty() ? _("(none)") : selectedIcon.c_str());
        auto* pickIcon = new Fl_Button(x + fieldW - pickIconW, y, pickIconW, h, _("Browse..."));
        pickIcon->callback(pickIconCb,this);

        y += h + gap;
        int colorLabelW = textWidth(_("Color")) + 10;
        int colorW = std::min(260, fieldW - colorLabelW);
        colorCh = new Fl_Choice(x + colorLabelW, y, colorW, h, _("Color"));
        colorCh->add(_("System"));
        const char* names[] = {"1","2","3","4","5","6","7","8","9","10"};
        for (auto* n : names) colorCh->add(n);
        colorCh->value(std::max(0, rec.iconColor + 1));
        y+=h+gap;

        auto* permBox = new Fl_Group(10,y,W-20,170,_("Permissions"));
        permBox->box(FL_ENGRAVED_FRAME); permBox->align(FL_ALIGN_TOP_LEFT); permBox->color(g_bg);
        permNames = ScriptStore::knownPermissions();
        int px=20, py=y+25;
        int colW = (W - 60) / 2;
        for (size_t i=0;i<permNames.size();i++) {
            int col = (int)(i%2); int row = (int)(i/2);
            auto* cb = new Fl_Check_Button(px + col*colW, py + row*30, colW - 10, 24, permNames[i].c_str());
            bool checked = std::find(rec.permissions.begin(), rec.permissions.end(), permNames[i]) != rec.permissions.end();
            cb->value(checked?1:0);
            permChecks.push_back(cb);
        }
        permBox->end();
        y += 180;

        int saveW = fitButtonW(_("Save"));
        int cancelW = fitButtonW(_("Cancel"));
        auto* save = new Fl_Button(W - 20 - cancelW - 10 - saveW, y, saveW, 30, _("Save")); save->callback(saveCb,this);
        auto* cancel = new Fl_Button(W - 20 - cancelW, y, cancelW, 30, _("Cancel")); cancel->callback(cancelCb,this);
        y += 44;

        win->size(W, y);
        win->size_range(680, y);
        win->end(); win->set_modal();
        win->callback([](Fl_Widget*, void* v){ static_cast<ScriptDialog*>(v)->ok=false; static_cast<ScriptDialog*>(v)->win->hide(); }, this);
        win->show();
        while (win->shown()) Fl::wait();
        return ok;
    }
};

// ---------------- Runtime window ----------------
struct RunWindow {
    UiStore ui;
    QuickJsRuntime runtime;
    std::unique_ptr<Fl_Double_Window> win;
    Fl_Scroll* scroll = nullptr;
    Fl_Group* content = nullptr;
    Fl_Text_Buffer* logBuf = nullptr; // déclaré avant win: détruit après la fenêtre
    Fl_Text_Display* logBox = nullptr;
    Fl_Input* jsInput = nullptr;
    Fl_Box* splitBar = nullptr;
    Fl_Button* runJsBtn = nullptr;
    Fl_Button* reloadBtn = nullptr;
    std::unique_ptr<Fl_RGB_Image> windowIcon;
    long long renderedVersion = -1;
    int contentHeight = 0;
    int lastScrollW = 0;
    int lastScrollH = 0;
    int debugPaneH = 240; // execution/debug split: debug pane height (includes separator)
    int splitterH = 6;
    int lastWinH = 0;
    std::string scriptPath;
    ScriptRecord script;
    bool debug = false;

    RunWindow(const ScriptRecord& rec, bool dbg)
        : ui(g_settings.json5), runtime(ui), script(rec), debug(dbg) {
        scriptPath = rec.scriptPath;
    }

    static void closeCb(Fl_Widget*, void* v) {
        auto* self=(RunWindow*)v;
        self->saveWindowPos();
        if (self->win) self->win->hide();
    }

    void appendLog(const std::string& level, const std::string& message) {
        if (!logBox || !logBuf) { std::fprintf(stderr, "[%s] %s\n", level.c_str(), message.c_str()); return; }
        std::string line = "[" + level + "] " + message + "\n";
        logBuf->append(line.c_str());
        logBox->insert_position(logBuf->length());
        logBox->show_insert_position();
        logBox->redraw();
    }

    void clearLog() {
        if (!logBuf) return;
        logBuf->text("");
        if (logBox) {
            logBox->insert_position(0);
            logBox->show_insert_position();
            logBox->redraw();
        }
    }

    void updateScrollbar() {
        if (!scroll) return;
        lastScrollW = scroll->w();
        lastScrollH = scroll->h();
        if (scroll->children() <= 0) return;
        Fl_Widget* inner = scroll->child(0);
        Fl_Group* innerG = dynamic_cast<Fl_Group*>(inner);
        if (!innerG) return;

        // Measure actual child bounds relative to inner origin.
        int maxRight = innerG->x();
        int maxBottom = innerG->y();
        for (int i = 0; i < innerG->children(); i++) {
            Fl_Widget* c = innerG->child(i);
            if (!c || !c->visible()) continue;
            maxRight = std::max(maxRight, c->x() + c->w());
            maxBottom = std::max(maxBottom, c->y() + c->h());
        }
        // Marges: déclencher la scrollbar seulement quand l'espace restant au bord est < marge.
        // Horizontal = 8px, vertical = 0px (l'utilisateur demande un déclenchement au plus près).
        const int marginX = 8;
        const int marginY = 0;
        const int needW = std::max(0, (maxRight - innerG->x()) + marginX);
        const int needH = std::max(0, (maxBottom - innerG->y()) + marginY);

        // Solve overflow with scrollbar space feedback (both axes, same rule).
        bool hOverflow = false, vOverflow = false;
        int vw = scroll->w();
        int vh = scroll->h();
        for (int pass = 0; pass < 3; ++pass) {
            vw = scroll->w() - (vOverflow ? Fl::scrollbar_size() : 0);
            vh = scroll->h() - (hOverflow ? Fl::scrollbar_size() : 0);
            vw = std::max(1, vw);
            vh = std::max(1, vh);
            const bool h = needW > vw;
            const bool v = needH > vh;
            if (h == hOverflow && v == vOverflow) break;
            hOverflow = h; vOverflow = v;
        }
        vw = scroll->w() - (vOverflow ? Fl::scrollbar_size() : 0);
        vh = scroll->h() - (hOverflow ? Fl::scrollbar_size() : 0);
        vw = std::max(1, vw);
        vh = std::max(1, vh);

        int type = 0;
        if (hOverflow && vOverflow) type = Fl_Scroll::BOTH_ALWAYS;
        else if (hOverflow) type = Fl_Scroll::HORIZONTAL_ALWAYS;
        else if (vOverflow) type = Fl_Scroll::VERTICAL_ALWAYS;
        else type = 0;

        // No overflow on an axis => inner size == viewport on that axis.
        const int innerW = hOverflow ? std::max(vw, needW) : vw;
        const int innerH = vOverflow ? std::max(vh, needH) : vh;

        if (scroll->type() != type) {
            scroll->type(type);
            scroll->init_sizes();
        }
        if (innerG->w() != innerW || innerG->h() != innerH) {
            // IMPORTANT: Fl_Widget::resize (NOT Fl_Group::resize) to avoid rescaling children.
            innerG->Fl_Widget::resize(innerG->x(), innerG->y(), innerW, innerH);
            scroll->init_sizes();
        }
        scroll->redraw();
    }

    struct PendingValue { std::string sid; std::string wid; std::string value; bool commit=false; };
    struct PendingClick { std::string sid; std::string wid; };
    std::vector<PendingValue> pendingValues;
    std::vector<PendingClick> pendingClicks;

    void rebuildUi() {
        if (buildingLayout || !scroll || !content || !win) return;
        buildingLayout = true;
        auto focus = ui::focusedWidgetId();
        if (Fl::focus()) Fl::focus(nullptr);
        const int scrollX = scroll->x();
        const int scrollY = scroll->y();
        const int scrollW = scroll->w();
        const int scrollH = scroll->h();
        const int margin = 8;       // marge horizontale (gauche/droite) + haut
        const int marginBottom = 0;  // marge verticale bas

        auto buildOnce = [&](int layoutW) -> std::pair<Fl_Group*, int> {
            Fl_Group::current(scroll);
            ui::clearFocusMap();
            scroll->clear();
            ui::beginRenderContexts();
            scroll->begin();
            // Start at full viewport size; updateScrollbar() will adjust as needed.
            auto* inner = new Fl_Group(scrollX, scrollY, std::max(100, scrollW), std::max(100, scrollH));
            inner->begin();
            int y = scrollY + margin;
            bool anyScreen = false;
            for (const Screen& s : ui.snapshot()) {
                anyScreen = true;
                y += ui::renderScreen(inner, s, scrollX + margin, y, layoutW,
                    [this](const std::string& sid, const std::string& wid){ pendingClicks.push_back({sid, wid}); },
                    [this](const std::string& sid, const std::string& wid, const std::string& v, bool commit){
                        pendingValues.push_back({sid, wid, v, commit});
                    },
                    ui.rawValues());
                y += 10;
            }
            inner->end();
            if (anyScreen) y -= 10;
            // Bottom margin.
            const int ch = std::max(0, (y - scrollY) + marginBottom);
            // IMPORTANT: Fl_Widget::resize (NOT Fl_Group::resize) to avoid rescaling children.
            inner->Fl_Widget::resize(scrollX, scrollY, std::max(1, scrollW), std::max(scrollH, ch));
            scroll->resizable(nullptr);
            scroll->end();
            return {inner, ch};
        };

        // Pass 1: layout with 8px left+right margins.
        int layoutW = std::max(100, scrollW - margin * 2);
        auto built = buildOnce(layoutW);
        content = built.first;
        contentHeight = built.second;

        // If vertical overflow is expected, relayout once with scrollbar width removed
        // so the right margin remains 8px when the vertical scrollbar appears.
        const bool needV = contentHeight > scrollH;
        const int layoutW2 = std::max(100, scrollW - Fl::scrollbar_size() - margin * 2);
        if (needV && layoutW2 != layoutW) {
            built = buildOnce(layoutW2);
            content = built.first;
            contentHeight = built.second;
        }

        lastScrollW = scroll->w();
        lastScrollH = scroll->h();
        scroll->type(0);
        scroll->scroll_to(0, 0);
        updateScrollbar();
        if (scrollW > 1 && scrollH > 1) scroll->damage(FL_DAMAGE_ALL);
        scroll->redraw();
        ui::restoreFocus(focus.first, focus.second);
        if (Fl_Widget* f = Fl::focus()) { if (scroll->contains(f)) scroll->scroll_to(scroll->xposition(), scroll->yposition()); }
        buildingLayout = false;
    }

    bool loadScript() {
        for (const auto& id : ui.screenIds()) ui.clear(id);
        renderedVersion = -1;
        std::string err;
        if (!runtime.reset(err)) { appendLog("error", err); return false; }
        runtime.setPermissions(script.permissions);
        runtime.setStartupFunction(script.startupFunction);
        if (!runtime.evalFile(scriptPath, err)) { appendLog("error", err); return false; }
        //appendLog("info", std::string("Loaded: ") + scriptPath);
        return true;
    }

    void saveWindowPos() {
        if (!win || script.id.empty()) return;
        // Save the execution-pane size as the "normal" script window size.
        int saveH = win->h();
        if (debug) saveH = std::max(120, win->h() - debugTotalH());
        WindowPosition wp; wp.x = win->x(); wp.y = win->y(); wp.w = win->w(); wp.h = saveH; wp.valid = true;
        g_settings.scriptWindows[script.id] = wp;
        g_store.saveSettings(g_settings);
    }

    bool buildingLayout = false;

    int debugTotalH() const {
        // Pane height reserved for debug UI (separator + console + JS input row).
        // This is the single source of truth for debug pane sizing.
        if (!debug) return 0;
        int minRun = 80;
        int maxDbg = std::max(140, (win ? win->h() : 0) - minRun);
        return std::clamp(debugPaneH, 140, maxDbg);
    }

    void layoutChildren() {
        if (!win || !scroll) return;
        int W = win->w();
        int H = win->h();
        int dbgH = debugTotalH();
        // -1px: réduit légèrement la sous-fenêtre d'exécution pour que le seuil
        // de déclenchement vertical de la scrollbar soit au plus près du contenu.
        int runH = std::max(45, H - dbgH - 10);
        scroll->resize(0, 0, W, runH);
        if (!debug) return;

        int splitY = runH;
        int logLabelH = 18;   // room for "Debug console" label above log box
        int inputH = 30;
        int pad = 10;
        int inputLabelH = 24; // room for "Commande JS" label above input (avoids overlap with log)
        int logY = splitY + splitterH + logLabelH;
        int logH = std::max(40, H - logY - inputLabelH - inputH - pad);
        int iy = logY + logH + inputLabelH;
        if (splitBar) splitBar->resize(0, splitY, W, splitterH);
        if (logBox) logBox->resize(10, logY, W - 20, logH);
        int runW = fitButtonW(_("Run JS"));
        int refreshW = fitButtonW(_("Refresh"));
        if (jsInput) jsInput->resize(10, iy, std::max(60, W - 30 - runW - 10 - refreshW), inputH);
        if (runJsBtn) runJsBtn->resize(W - 10 - refreshW - 10 - runW, iy, runW, inputH);
        if (reloadBtn) reloadBtn->resize(W - 10 - refreshW, iy, refreshW, inputH);
    }

    void buildLayout() {
        if (!win) return;
        buildingLayout = true;
        int W = win->w();
        int H = win->h();
        scroll = nullptr;
        content = nullptr;
        logBox = nullptr;
        jsInput = nullptr;
        splitBar = nullptr;
        runJsBtn = nullptr;
        reloadBtn = nullptr;
        win->begin();
        win->clear();

        int dbgH = debugTotalH();
        int scrollH = std::max(45, H - dbgH);
        scroll = new Fl_Scroll(0, 0, W, scrollH);
        scroll->begin();
        content = new Fl_Group(0, 0, std::max(100, W-20), scrollH);
        content->end();
        scroll->end();
        scroll->type(0);
        scroll->scrollbar.align(FL_ALIGN_RIGHT | FL_ALIGN_BOTTOM);
        scroll->box(FL_FLAT_BOX);
        scroll->color(g_bg);
        content->resizable(nullptr);

        if (debug) {
            // Thin horizontal separator between execution area and debug console.
            splitBar = new SplitBar(0, scrollH, W, splitterH, this);

            logBuf = new Fl_Text_Buffer();
            logBox = new Fl_Text_Display(10, scrollH + splitterH + 18, W-20, 100, _("Debug console"));
            logBox->buffer(logBuf);
            logBox->align(FL_ALIGN_TOP_LEFT);
            logBox->textfont(FL_COURIER);
            logBox->textsize(12);
            logBox->wrap_mode(Fl_Text_Display::WRAP_NONE, 0);
            logBox->scrollbar_align(FL_ALIGN_RIGHT | FL_ALIGN_BOTTOM);

            jsInput = new Fl_Input(10, H - 40, W - 160, 30, _("JS command"));
            jsInput->align(FL_ALIGN_TOP_LEFT);
            runJsBtn = new Fl_Button(W - 150, H - 40, 70, 30, _("Run JS"));
            reloadBtn = new Fl_Button(W - 70, H - 40, 60, 30, _("Refresh"));
            runJsBtn->callback([](Fl_Widget*, void* v){
                auto* self=(RunWindow*)v;
                if(!self->jsInput) return;
                const char* txt=self->jsInput->value();
                if(!txt||!*txt) return;
                std::string err;
                if(!self->runtime.evalCommand(txt, err)) self->appendLog("error", err);
                else self->appendLog("info", std::string("JS> ") + txt);
            }, this);
            reloadBtn->callback([](Fl_Widget*, void* v){ static_cast<RunWindow*>(v)->loadScript(); }, this);
        }

        layoutChildren();
        win->resizable(scroll);
        win->end();
        win->callback(closeCb, this);
        renderedVersion = -1; // force rebuild
        buildingLayout = false;
    }

    struct SplitBar : public Fl_Box {
        RunWindow* self;
        int dragStartY = 0;
        int dragStartPaneH = 0;
        SplitBar(int X,int Y,int W,int H, RunWindow* s):Fl_Box(X,Y,W,H),self(s) {
            box(FL_FLAT_BOX);
            color(fl_rgb_color(130,130,130));
        }
        int handle(int event) override {
            switch (event) {
                case FL_ENTER:
                    fl_cursor(FL_CURSOR_NS);
                    return 1;
                case FL_LEAVE:
                    fl_cursor(FL_CURSOR_DEFAULT);
                    return 1;
                case FL_PUSH:
                    if (Fl::event_button() == FL_LEFT_MOUSE) {
                        dragStartY = Fl::event_y_root();
                        dragStartPaneH = self ? self->debugPaneH : 0;
                        return 1;
                    }
                    break;
                case FL_DRAG:
                    if (self && (Fl::event_state() & FL_BUTTON1)) {
                        int dy = Fl::event_y_root() - dragStartY;
                        self->debugPaneH = dragStartPaneH - dy;
                        self->applySplit();
                        return 1;
                    }
                    break;
                case FL_RELEASE:
                    fl_cursor(FL_CURSOR_NS);
                    return 1;
                default: break;
            }
            return Fl_Box::handle(event);
        }
    };

    struct RunHostWindow : public Fl_Double_Window {
        RunWindow* self;
        RunHostWindow(int W,int H,const char* t, RunWindow* s):Fl_Double_Window(W,H,t),self(s) {}
        int handle(int event) override {
            if (event == FL_KEYDOWN) {
                const int key = Fl::event_key();
                if (key == FL_F + 5) { self->loadScript(); return 1; }
                if (key == FL_F + 12) { self->setDebug(!self->debug); return 1; }
                if (key == FL_Escape) { self->saveWindowPos(); hide(); return 1; }
            }
            return Fl_Double_Window::handle(event);
        }
        void resize(int X,int Y,int W,int H) override {
            Fl_Double_Window::resize(X,Y,W,H);
            if (self) self->onResize();
        }
    };

    int lastLayoutW = -1;
    bool needsRelayout = false;

    void applySplit() {
        if (buildingLayout || !win || !scroll) return;
        debugPaneH = debugTotalH();
        layoutChildren();
        updateScrollbar();
        runtime.setViewport(scroll->w(), scroll->h());
        if (win) win->redraw();
    }

    void onResize() {
        if (buildingLayout || !win || !scroll || !content) return;
        const int newH = win->h();
        if (debug) {
            // En mode debug, l'agrandissement vertical agrandit uniquement le log :
            // on conserve la hauteur de la zone d'exécution (scroll) en absorbant le delta
            // dans debugPaneH.
            if (lastWinH > 0) {
                const int delta = newH - lastWinH;
                if (delta != 0) debugPaneH += delta;
            }
            layoutChildren();
        } else {
            scroll->resize(0, 0, win->w(), newH);
        }
        lastWinH = newH;
        // Don't rebuild the widget tree during FLTK resize (unsafe). Defer to tick().
        if (win->w() != lastLayoutW) {
            lastLayoutW = win->w();
            needsRelayout = true;
        }
        // Keep scrollbar state coherent during continuous resize.
        updateScrollbar();
        runtime.setViewport(scroll->w(), scroll->h());
    }

    void show() {
        int W = debug ? 1100 : 900;
        int H = debug ? 760 : 640;
        auto itp = g_settings.scriptWindows.find(script.id);
        if (itp != g_settings.scriptWindows.end() && itp->second.valid) { W = itp->second.w; H = itp->second.h; }
        if (debug) {
            // Keep restored size as the execution-pane size when entering debug mode.
            debugPaneH = std::clamp(debugPaneH, 120, 500);
            H = H + debugPaneH;
        }

        auto* rw = new RunHostWindow(W, H, script.displayName().c_str(), this);
        win.reset(rw);
        win->color(g_bg);
        win->size_range(90, 45);
        if (itp != g_settings.scriptWindows.end() && itp->second.valid) {
            win->resize(itp->second.x, itp->second.y, W, H);
        }
        windowIcon.reset(loadIconSized(script.icon, g_store, 32));
        if (windowIcon) {
            win->icon((const Fl_RGB_Image*)windowIcon.get());
        }
        win->copy_label(script.displayName().c_str());

        buildLayout();

        runtime.onLog = [this](const std::string& level, const std::string& message) { appendLog(level, message); };
        runtime.onError = [this](const std::string& message) { appendLog("error", message); };
        runtime.onClearLog = [this]() { clearLog(); };
        ui.setRunner(&runtime);
        win->show();
        if (itp != g_settings.scriptWindows.end() && itp->second.valid) {
            // Re-apply after show: some platforms/FLTK may override pre-show geometry.
            int restoreH = itp->second.h;
            if (debug) restoreH = itp->second.h + debugTotalH();
            win->resize(itp->second.x, itp->second.y, itp->second.w, restoreH);
            if (debug) { layoutChildren(); updateScrollbar(); runtime.setViewport(scroll->w(), scroll->h()); }
        }
        if (windowIcon) win->icon((const Fl_RGB_Image*)windowIcon.get());
        win->copy_label(script.displayName().c_str());
        lastWinH = win->h();
        runtime.setViewport(scroll->w(), scroll->h());
        loadScript();
    }

    void setDebug(bool on) {
        if (debug == on) return;
        if (!win) { debug = on; return; }
        const int W = win->w();
        const int H = win->h();
        if (on) {
            // Keep execution pane height stable: grow window downward by debug pane.
            const int runH = (scroll ? scroll->h() : H);
            debug = true;
            debugPaneH = std::clamp(debugPaneH, 160, 500);
            win->size(W, runH + debugPaneH);
            // Window managers may constrain the final size; use the actual result so
            // layout never steals pixels from the execution pane.
            debugPaneH = std::clamp(win->h() - runH, 140, 800);
        } else {
            // Back to normal: keep execution pane height, drop debug pane.
            const int runH = (scroll ? scroll->h() : std::max(45, H - debugTotalH()));
            debug = false;
            win->size(W, std::max(120, runH));
        }
        buildLayout();
        win->redraw();
        runtime.setViewport(scroll->w(), scroll->h());
        rebuildUi();
        renderedVersion = ui.version();
    }

    bool shown() const { return win && win->shown(); }
    void tick() {
        // Drain UI callbacks first; handlers may mutate state and request rebuild.
        if (!pendingValues.empty() || !pendingClicks.empty()) {
            auto values = std::move(pendingValues);
            auto clicks = std::move(pendingClicks);
            pendingValues.clear();
            pendingClicks.clear();
            for (auto& e : values) ui.setValue(e.sid, e.wid, e.value, e.commit);
            for (auto& c : clicks) ui.click(c.sid, c.wid);
        }
        runtime.pump();
        if (runtime.exitRequested()) { saveWindowPos(); if (win) win->hide(); return; }
        const long long v = ui.version();
        bool widthChanged = scroll && (scroll->w() != lastScrollW);
        if (needsRelayout && scroll) {
            needsRelayout = false;
            lastLayoutW = win ? win->w() : lastLayoutW;
            rebuildUi();
            renderedVersion = ui.version();
            return;
        }
        if (v != renderedVersion || widthChanged) { rebuildUi(); renderedVersion = v; }
        else updateScrollbar();
    }
};

// ---------------- Main store window ----------------
class StoreWindow {
public:
    std::unique_ptr<Fl_Double_Window> win;
    Fl_Hold_Browser* list = nullptr;
    std::vector<ScriptRecord> scripts;
    std::vector<std::unique_ptr<RunWindow>> runs;
    std::vector<std::unique_ptr<Fl_Image>> listIcons;
    Fl_Button *bLaunch=nullptr,*bDebug=nullptr,*bAdd=nullptr,*bEdit=nullptr,*bDup=nullptr,*bDel=nullptr,*bClose=nullptr;

    static void onLaunch(Fl_Widget*, void* v) { static_cast<StoreWindow*>(v)->launchSelected(false); }
    static void onDebug(Fl_Widget*, void* v) { static_cast<StoreWindow*>(v)->launchSelected(true); }
    static void onAdd(Fl_Widget*, void* v) { static_cast<StoreWindow*>(v)->addScript(); }
    static void onEdit(Fl_Widget*, void* v) { static_cast<StoreWindow*>(v)->editScript(); }
    static void onDuplicate(Fl_Widget*, void* v) { static_cast<StoreWindow*>(v)->duplicateScript(); }
    static void onDelete(Fl_Widget*, void* v) { static_cast<StoreWindow*>(v)->deleteScript(); }
    static void onClose(Fl_Widget*, void* v) {
        auto* self = static_cast<StoreWindow*>(v);
        if (self->win) {
            g_settings.mainWindow = {self->win->x(), self->win->y(), self->win->w(), self->win->h(), true};
            g_store.saveSettings(g_settings);
            self->win->hide();
        }
    }
    static void onSelect(Fl_Widget*, void* v) { static_cast<StoreWindow*>(v)->updateButtons(); }

    int selectedIndex() const { return list ? (list->value() - 1) : -1; }

    void updateButtons() {
        bool has = selectedIndex() >= 0;
        auto set = [has](Fl_Button* b){ if(!b) return; if(has) b->activate(); else b->deactivate(); };
        set(bLaunch); set(bDebug); set(bEdit); set(bDup); set(bDel);
    }

    void refresh() {
        scripts = g_store.loadScripts();
        list->clear();
        listIcons.clear();
        for (auto& sc : scripts) {
            std::string label = sc.displayName();
            if (!sc.startupFunction.empty()) label += "  [" + sc.startupFunction + "]";
            list->add(label.c_str());
            Fl_Image* icon = loadIconSized(sc.icon, g_store, 32);
            if (icon) { list->icon(list->size(), icon); listIcons.emplace_back(icon); }
        }
        if (list->size() > 0 && (list->value() < 1 || list->value() > list->size())) list->value(1);
        updateButtons();
    }

    void save() { g_store.saveScripts(scripts); g_store.gc(scripts); }

    ScriptRecord* selected() {
        int i = selectedIndex();
        if (i < 0 || i >= (int)scripts.size()) return nullptr;
        return &scripts[i];
    }

    void launchRecord(const ScriptRecord& rec, bool dbg) {
        if (rec.scriptPath.empty() || !fs::exists(fs::path(rec.scriptPath))) {
            fl_alert("%s\n%s", _("Cannot read script file"), rec.scriptPath.c_str());
            return;
        }
        auto rw = std::make_unique<RunWindow>(rec, dbg);
        rw->show();
        runs.push_back(std::move(rw));
    }

    void launchSelected(bool dbg) {
        auto* srec = selected();
        if (!srec) return;
        launchRecord(*srec, dbg);
    }

    void addScript() {
        ScriptRecord r;
        ScriptDialog dlg(g_store, r);
        if (!dlg.showModal()) return;
        dlg.rec.id = ScriptStore::makeId();
        scripts.push_back(dlg.rec);
        save();
        refresh();
        for (int i=0;i<(int)scripts.size();i++) if (scripts[i].id == dlg.rec.id) { list->value(i+1); break; }
        updateButtons();
    }

    void editScript() {
        auto* srec = selected();
        if (!srec) return;
        ScriptRecord copy = *srec;
        ScriptDialog dlg(g_store, copy);
        if (!dlg.showModal()) return;
        *srec = dlg.rec;
        save();
        refresh();
    }

    void duplicateScript() {
        auto* srec = selected();
        if (!srec) return;
        ScriptRecord copy = *srec;
        copy.id = ScriptStore::makeId();
        copy.name = copy.name + _(" - Copy");
        if (!copy.keyFile.empty()) {
            std::string newKey = g_store.duplicateKey(copy.keyFile);
            if (!newKey.empty()) copy.keyFile = newKey;
        }
        // make an independent script copy in store
        if (!copy.scriptPath.empty() && fs::exists(fs::path(copy.scriptPath))) {
            try {
                std::string data;
                { std::ifstream f(copy.scriptPath, std::ios::binary); std::ostringstream ss; ss<<f.rdbuf(); data=ss.str(); }
                if (!data.empty()) {
                    fs::path p(copy.scriptPath);
                    std::string ext = p.extension().string(); if (ext.empty()) ext = ".js";
                    fs::path dest = fs::path(g_store.dir()) / "scripts" / (p.stem().string() + "-copy-" + ScriptStore::makeId().substr(0,6) + ext);
                    std::ofstream out(dest, std::ios::binary); out<<data; out.close();
                    if (out.good()) copy.scriptPath = dest.string();
                }
            } catch (...) {}
        }
        scripts.push_back(copy);
        save();
        refresh();
        for (int i=0;i<(int)scripts.size();i++) if (scripts[i].id == copy.id) { list->value(i+1); break; }
        updateButtons();
    }

    void deleteScript() {
        int i = selectedIndex();
        if (i < 0 || i >= (int)scripts.size()) return;
        if (fl_choice("%s", _("Cancel"), _("Delete"), nullptr, _("Delete this script?")) != 1) return;
        scripts.erase(scripts.begin() + i);
        save();
        refresh();
    }

    static void onListCb(Fl_Widget*, void* v) {
        auto* self = static_cast<StoreWindow*>(v);
        self->updateButtons();
        if (Fl::event() == FL_RELEASE && Fl::event_clicks() > 0) {
            self->launchSelected(false);
            Fl::event_clicks(0);
        }
    }

    void show() {
        const int gap = 8;
        const int bh = 30;
        // Boutons de taille fixe, adaptÃ©s au plus grand texte.
        int bw = 0;
        for (const char* lbl : {_("Launch"), _("Debug"), _("Add"), _("Edit"), _("Duplicate"), _("Delete"), _("Close")}) {
            bw = std::max(bw, fitButtonW(lbl));
        }
        int wLaunch=bw, wDebug=bw, wAdd=bw, wEdit=bw, wDup=bw, wDel=bw, wClose=bw;
        int buttonsW = 10 + wLaunch+gap+wDebug+gap+wAdd+gap+wEdit+gap+wDup+gap+wDel + gap + wClose + 10;
        int W = std::max(720, buttonsW);
        fl_font(FL_HELVETICA, FL_NORMAL_SIZE);
        int rowH = std::max(34, fl_height() + 10); // room for 32px icon
        int listTop = 30;
        int bottomH = 60;
        int minH = listTop + rowH*3 + 20 + bottomH;
        int H = std::max(420, minH);
        if (g_settings.mainWindow.valid) { W = std::max(W, g_settings.mainWindow.w); H = std::max(H, g_settings.mainWindow.h); }

        win = std::make_unique<Fl_Double_Window>(W, H, _("TuxedoJS - Scripts"));
        win->color(g_bg);
        win->size_range(buttonsW, minH);
        tuxjs::ui::installAppIcon();
        win->copy_label(_("TuxedoJS - Scripts"));

        list = new Fl_Hold_Browser(10, 20, W-20, H-90, _("Scripts"));
        list->align(FL_ALIGN_TOP_LEFT);
        list->callback(onListCb, this);
        list->when(FL_WHEN_RELEASE | FL_WHEN_CHANGED | FL_WHEN_ENTER_KEY_ALWAYS);
        list->has_scrollbar(Fl_Browser_::BOTH);

        int by = H - 45;
        auto* btnRow = new Fl_Group(0, by - 5, W, 55);
        btnRow->begin();
        int bx = 10;
        bLaunch = new Fl_Button(bx, by, wLaunch, bh, _("Launch")); bLaunch->callback(onLaunch, this); bx += wLaunch+gap;
        bDebug  = new Fl_Button(bx, by, wDebug,  bh, _("Debug"));  bDebug->callback(onDebug, this); bx += wDebug+gap;
        bAdd    = new Fl_Button(bx, by, wAdd,    bh, _("Add"));    bAdd->callback(onAdd, this); bx += wAdd+gap;
        bEdit   = new Fl_Button(bx, by, wEdit,   bh, _("Edit"));   bEdit->callback(onEdit, this); bx += wEdit+gap;
        bDup    = new Fl_Button(bx, by, wDup,    bh, _("Duplicate")); bDup->callback(onDuplicate, this); bx += wDup+gap;
        bDel    = new Fl_Button(bx, by, wDel,    bh, _("Delete")); bDel->callback(onDelete, this);
        bClose  = new Fl_Button(W-10-wClose, by, wClose, bh, _("Close")); bClose->callback(onClose, this);
        auto* spacer = new Fl_Box(bx + wDel + gap, by, std::max(1, W - (bx + wDel + gap) - (10 + wClose)), bh);
        spacer->box(FL_NO_BOX);
        btnRow->end();
        btnRow->resizable(spacer); // only spacer stretches; buttons keep fixed widths

        win->end();
        win->resizable(list);
        if (g_settings.mainWindow.valid) {
            win->resize(g_settings.mainWindow.x, g_settings.mainWindow.y, g_settings.mainWindow.w, g_settings.mainWindow.h);
        }
        win->callback([](Fl_Widget*, void* v){
            auto* self = static_cast<StoreWindow*>(v);
            if (self->win) {
                g_settings.mainWindow = {self->win->x(), self->win->y(), self->win->w(), self->win->h(), true};
                g_store.saveSettings(g_settings);
                self->win->hide();
            }
        }, this);

        refresh();
        if (list->size() > 0) list->value(1);
        updateButtons();
        win->show();
        if (g_settings.mainWindow.valid) {
            // Re-apply after show to avoid platform default placement overriding saved geometry.
            win->resize(g_settings.mainWindow.x, g_settings.mainWindow.y, g_settings.mainWindow.w, g_settings.mainWindow.h);
        }
    }

    bool shown() const { return win && win->shown(); }
    void tick() {
        // keyboard shortcuts for active run window
        if (Fl::event_key() == (FL_F + 5) || Fl::event_key() == (FL_F + 12)) {
            // handled in handler
        }
        for (auto it = runs.begin(); it != runs.end(); ) {
            if (!(*it)->shown()) { (*it)->saveWindowPos(); it = runs.erase(it); }
            else { (*it)->tick(); ++it; }
        }
    }
    bool hasRunning() const { return !runs.empty(); }

    RunWindow* findRunWindow(Fl_Window* w) {
        for (auto& r : runs) if (r->win && r->win.get() == w) return r.get();
        return nullptr;
    }
};

static StoreWindow* g_storeWin = nullptr;

static int globalKeyHandler(int event) {
    if (event != FL_KEYDOWN && event != FL_SHORTCUT) return 0;
    const int key = Fl::event_key();
    if (key != FL_Escape) return 0;
    Fl_Window* top = Fl::modal() ? Fl::modal() : Fl::first_window();
    Fl_Widget* fw = Fl::focus();
    if (fw && fw->window()) top = fw->window();
    for (Fl_Window* w = Fl::first_window(); w; w = Fl::next_window(w)) {
        if (w->visible()) top = w;
    }
    if (!top) return 0;
    if (g_storeWin && g_storeWin->win && top == g_storeWin->win.get()) {
        g_settings.mainWindow = {top->x(), top->y(), top->w(), top->h(), true};
        g_store.saveSettings(g_settings);
    }
    if (g_storeWin) {
        RunWindow* rw = g_storeWin->findRunWindow(top);
        if (rw) rw->saveWindowPos();
    }
    top->hide();
    return 1;
}

static void showHelpDialog(const std::string& message) {
    Fl_Text_Buffer buffer;
    buffer.text(message.c_str());
    Fl_Double_Window win(820, 620, _("TuxedoJS - Help"));
    win.color(g_bg);
    Fl_Text_Display text(10,10,800,560);
    text.buffer(buffer);
    text.textfont(FL_COURIER);
    text.textsize(13);
    text.wrap_mode(Fl_Text_Display::WRAP_AT_BOUNDS, 0);
    Fl_Button ok(710,580,100,30, _("OK"));
    ok.callback([](Fl_Widget*, void* w){ static_cast<Fl_Window*>(w)->hide(); }, &win);
    win.end();
    win.resizable(text);
    win.set_modal();
    win.callback([](Fl_Widget*, void* w){ static_cast<Fl_Window*>(w)->hide(); }, &win);
    win.show();
    while (win.shown()) Fl::wait();
}

static std::string normalizeName(std::string s) {
    // case-insensitive, trim spaces
    auto ltrim = s.find_first_not_of(" \t\r\n");
    auto rtrim = s.find_last_not_of(" \t\r\n");
    s = (ltrim == std::string::npos) ? std::string() : s.substr(ltrim, rtrim - ltrim + 1);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c){ return (char)std::tolower(c); });
    return s;
}

static std::string resolveScriptPath(const std::string& scriptArg, ScriptRecord& out, bool& foundInStore) {
    foundInStore = false;
    fs::path p(scriptArg);
    if (fs::exists(p)) {
        std::string absPath = fs::absolute(p).string();
        // If this file is already in the store, keep its id/icon/positions/permissions.
        auto list = g_store.loadScripts();
        for (auto& srec : list) {
            std::error_code ec;
            if (fs::weakly_canonical(fs::path(srec.scriptPath), ec) == fs::weakly_canonical(p, ec)) {
                out = srec; foundInStore = true; return srec.scriptPath;
            }
        }
        out = ScriptRecord{};
        out.name = p.stem().string();
        out.scriptPath = absPath;
        std::error_code ec;
        fs::path canon = fs::weakly_canonical(p, ec);
        out.id = "path:" + (ec ? absPath : canon.string()); // stable id for window position persistence
        return out.scriptPath;
    }

    auto list = g_store.loadScripts();
    const std::string needle = normalizeName(scriptArg);
    for (auto& srec : list) {
        if (srec.id == scriptArg || normalizeName(srec.name) == needle || normalizeName(srec.displayName()) == needle) {
            out = srec; foundInStore = true; return srec.scriptPath;
        }
    }
    // match by filename with or without .js
    for (auto& srec : list) {
        std::string fn = fs::path(srec.scriptPath).filename().string();
        std::string stem = fs::path(srec.scriptPath).stem().string();
        if (normalizeName(fn) == needle || normalizeName(stem) == needle) { out=srec; foundInStore=true; return srec.scriptPath; }
    }
    return {};
}

int main(int argc, char** argv) {
    g_settings = g_store.loadSettings();
    applyLang(g_settings.language);

    tuxjs::LaunchRequest req = tuxjs::parseCli(argc, argv);
    if (!req.lang.empty()) { g_settings.language = req.lang; applyLang(req.lang); }
    if (req.json5) g_settings.json5 = true;

    if (req.kind == tuxjs::LaunchRequest::Kind::Version) {
        std::cout << "TuxedoJS " << sm::kVersion << std::endl;
        return 0;
    }
    if (req.kind == tuxjs::LaunchRequest::Kind::Error) {
        std::cerr << req.message << std::endl;
        return req.exitCode;
    }
    if (req.kind == tuxjs::LaunchRequest::Kind::Help) {
        tuxjs::printHelpConsole();
        Fl::scheme("gtk+");
        tuxjs::ui::installAppIcon();
        showHelpDialog(req.message);
        return 0;
    }

    bool checkOnly = (req.kind == tuxjs::LaunchRequest::Kind::RunScript && req.message == "check");
    if (checkOnly) {
        std::string scriptArg = req.script;
        if (scriptArg.empty()) { std::cerr << "Missing script for --check" << std::endl; return 2; }
        ScriptRecord rec; bool inStore=false;
        std::string path = resolveScriptPath(scriptArg, rec, inStore);
        if (path.empty()) { std::cerr << "Script not found: " << scriptArg << std::endl; return 2; }
        UiStore ui(g_settings.json5);
        QuickJsRuntime runtime(ui);
        ui.setRunner(&runtime);
        std::string err;
        if (!runtime.reset(err)) { std::cerr << err << std::endl; return 1; }
        if (inStore) { runtime.setPermissions(rec.permissions); runtime.setStartupFunction(req.startup.empty()?rec.startupFunction:req.startup); }
        else { runtime.setStartupFunction(req.startup); }
        if (!runtime.evalFile(path, err)) { std::cerr << err << std::endl; return 1; }
        std::cout << "OK" << std::endl;
        return 0;
    }

    Fl::scheme("gtk+");
    tuxjs::ui::installAppIcon();
    Fl::add_handler(globalKeyHandler);

    if (req.kind == tuxjs::LaunchRequest::Kind::RunScript) {
        ScriptRecord rec; bool inStore=false;
        std::string path = resolveScriptPath(req.script, rec, inStore);
        if (path.empty() || !fs::exists(fs::path(path))) {
            std::cerr << "Script not found: " << req.script << std::endl;
            fl_alert("%s\n%s", _("Cannot read script file"), req.script.c_str());
            return 2;
        }
        rec.scriptPath = path;
        if (!req.startup.empty()) rec.startupFunction = req.startup;
        if (!inStore) { rec.permissions.clear(); }
        // Ensure stable id for window-position persistence (path launches).
        if (rec.id.empty()) {
            std::error_code ec;
            fs::path canon = fs::weakly_canonical(fs::path(rec.scriptPath), ec);
            rec.id = "path:" + (ec ? fs::absolute(fs::path(rec.scriptPath)).string() : canon.string());
        }
        // for a standalone run, keep a StoreWindow-like container for F5/F12
        StoreWindow storeWin;
        g_storeWin = &storeWin;
        storeWin.launchRecord(rec, req.debug);
        while (storeWin.hasRunning()) {
            Fl::wait(0.02);
            storeWin.tick();
        }
        g_store.saveSettings(g_settings);
        g_storeWin = nullptr;
        return 0;
    }

    StoreWindow storeWin;
    g_storeWin = &storeWin;
    storeWin.show();

    while (storeWin.shown() || storeWin.hasRunning()) {
        Fl::wait(0.02);
        storeWin.tick();
    }
    if (storeWin.win) {
        g_settings.mainWindow = {storeWin.win->x(), storeWin.win->y(), storeWin.win->w(), storeWin.win->h(), true};
    }
    g_store.saveSettings(g_settings);
    g_storeWin = nullptr;
    return 0;
}

































