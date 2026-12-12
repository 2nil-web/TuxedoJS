#pragma once
#include "core/Widgets.h"
#include "core/UiStore.h"
#include <FL/Fl_Group.H>
#include <functional>
#include <map>
#include <string>

namespace ui {
using ButtonCb = std::function<void(const std::string& screenId, const std::string& widgetId)>;
using ValueCb = std::function<void(const std::string& screenId, const std::string& widgetId,
                                   const std::string& value, bool commit)>;

constexpr int kScreenCardPadding = 8;

int renderScreen(Fl_Group* parent, const sm::Screen& screen, int x, int y, int W,
                 ButtonCb onButton, ValueCb onValue,
                 const std::map<std::string,std::string>& storedValues = {});

void clearFocusMap();
void beginRenderContexts();
std::pair<std::string,std::string> focusedWidgetId();
void restoreFocus(const std::string& screenId, const std::string& widgetId);
} // namespace ui


