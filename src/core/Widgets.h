#pragma once
#include "core/Icons.h"
#include "core/Json.h"
#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sm
{

// ---------------------------------------------------------------------------
// Responsive layout primitives
// ---------------------------------------------------------------------------

struct Viewport
{
  int width = 0;
  int height = 0;
  std::string breakpoint = "xs";
};

void trim(std::string &s);
std::string breakpointOf(int width);
int breakpointRank(const std::string &name); // xs=0 .. xl=4, -1 when unknown

// A value may be a number or a per-breakpoint map ({ "xs": 1, "md": 2 }).
int resolveInt(const JsonValue &v, const std::string &breakpoint, int def);
std::string resolveToken(const JsonValue &v, const std::string &breakpoint, const std::string &def);

struct LayoutSpec
{
  std::string type = "flow";
  JsonValue columns;
  JsonValue gap;
  std::string align;
  std::string density;
  std::string scroll;
  int columnsAt(const std::string &breakpoint) const
  {
    return std::max(1, resolveInt(columns, breakpoint, 1));
  }
};

LayoutSpec parseLayout(const JsonObjectOrdered &m);
int layoutColumns(const JsonObjectOrdered &layout, const std::string &breakpoint);

struct Theme
{
  std::string accent;
  std::string radius;
  std::string spacing;
  std::string density;
};
Theme parseTheme(const JsonObjectOrdered &m);

// ISO-8601 UTC timestamp, second precision ("2026-11-30T12:00:00Z").
std::string isoNow();

// ---------------------------------------------------------------------------
// Handlers
// ---------------------------------------------------------------------------

struct Handler
{
  std::string match = "*";
  std::string lang = "js";
  JsonValue code; // inline source
  std::optional<std::string> call;
  // Optional budgets / capabilities declared by the document (TuxedoJS extension).
  JsonValue timeout;     // number (ms) or null
  JsonValue permissions; // array of strings or null
};
using HandlerList = std::vector<Handler>;

HandlerList parseHandlers(const JsonValue &value);

// ---------------------------------------------------------------------------
// Widget model
// ---------------------------------------------------------------------------

struct Widget
{
  virtual ~Widget() = default;
  virtual std::shared_ptr<Widget> clone() const = 0;
  std::string type;
  // Common layout / event fields accepted by every widget.
  std::string id;
  JsonValue span;
  JsonValue order;
  std::string show;
  std::string hide;
  bool visible = true;
  bool grow = false;
  std::string klass;
  JsonObjectOrdered onEvents;

  HandlerList handlersFor(const std::string &event) const;
};
using WidgetPtr = std::shared_ptr<Widget>;

#define SM_CLONE(T)                                                                                                                                                                                                                                            \
  std::shared_ptr<Widget> clone() const override                                                                                                                                                                                                               \
  {                                                                                                                                                                                                                                                            \
    return std::make_shared<T>(*this);                                                                                                                                                                                                                         \
  }
struct TextW : Widget
{
  std::string text;
  std::string style;
  TextW(std::string t, std::string s) : text(std::move(t)), style(std::move(s))
  {
    type = "text";
  }
  SM_CLONE(TextW)
};
struct DividerW : Widget
{
  DividerW()
  {
    type = "divider";
  }
  SM_CLONE(DividerW)
};
struct TableW : Widget
{
  std::vector<std::string> columns;
  std::vector<std::vector<std::string>> rows;
  bool dense = false;
  TableW()
  {
    type = "table";
  }
  SM_CLONE(TableW)
};
struct KvW : Widget
{
  std::vector<std::pair<std::string, std::string>> items;
  KvW()
  {
    type = "kv";
  }
  SM_CLONE(KvW)
};
struct ButtonW : Widget
{
  std::string label;
  std::optional<std::string> send;
  bool newline = true;
  std::string style = "primary";
  std::optional<std::string> confirm;
  std::optional<IconRef> icon;
  ButtonW()
  {
    type = "button";
  }
  SM_CLONE(ButtonW)
};
struct InputW : Widget
{
  std::string label, placeholder, defaultValue;
  std::string kind = "text"; // text, password, number, email, search
  bool secret = false, numeric = false;
  std::string width; // largeur visuelle: nombre/"260px", "50%", "12ch" (vide = auto)
  InputW()
  {
    type = "input";
  }
  SM_CLONE(InputW)
};
struct Option
{
  std::string label, value;
};
struct SelectW : Widget
{
  std::string label, defaultValue;
  std::vector<Option> options;
  SelectW()
  {
    type = "select";
  }
  SM_CLONE(SelectW)
  std::string effectiveDefault() const
  {
    if (!defaultValue.empty())
      return defaultValue;
    return options.empty() ? "" : options[0].value;
  }
};
struct CheckboxW : Widget
{
  std::string label;
  bool defaultValue = false;
  CheckboxW()
  {
    type = "checkbox";
  }
  SM_CLONE(CheckboxW)
};
struct ProgressW : Widget
{
  std::string label, text;
  std::optional<float> fraction;
  ProgressW()
  {
    type = "progress";
  }
  SM_CLONE(ProgressW)
};
struct ImageW : Widget
{
  std::string src, alt;
  std::optional<IconRef> icon;
  int width = 0;
  ImageW()
  {
    type = "image";
  }
  SM_CLONE(ImageW)
};
struct ContainerW : Widget
{
  std::vector<WidgetPtr> children;
  JsonValue columns;
  std::string label;
  ContainerW(std::string t, std::string lbl = "") : label(std::move(lbl))
  {
    type = std::move(t);
  }
  SM_CLONE(ContainerW)
};
struct UnknownW : Widget
{
  UnknownW(std::string t)
  {
    type = std::move(t);
  }
  SM_CLONE(UnknownW)
};

// ---------------------------------------------------------------------------
// Screen
// ---------------------------------------------------------------------------

struct Screen
{
  std::string id;
  std::optional<std::string> title;
  std::vector<WidgetPtr> widgets; // parsed top-level widgets (containers included)
  std::optional<IconRef> icon;

  // Raw document kept for ctx.render() and id-based update patches.
  JsonObjectOrdered document;
  std::vector<JsonValue> widgetDocs;

  JsonObjectOrdered layout;  // raw layout object
  JsonObjectOrdered theme;   // raw theme object
  JsonObjectOrdered state;   // merged mutable state
  JsonObjectOrdered on;      // document handlers
  JsonObjectOrdered scripts; // language -> functions

  int tabIndex = 0;       // remembered tabs selection
  std::string breakpoint; // resolved when building a snapshot
};

struct Fields
{
  static std::optional<std::string> display(const JsonValue &v);
  static std::string str(const JsonObjectOrdered &m, const std::string &key, const std::string &def = "");
  static bool boolean(const JsonObjectOrdered &m, const std::string &key, bool def = false);
  static std::optional<double> num(const JsonObjectOrdered &m, const std::string &key);
};

struct WidgetParser
{
  static std::vector<WidgetPtr> widgetsOf(const JsonObjectOrdered &block);
  static std::vector<JsonValue> documentsOf(const JsonObjectOrdered &block);
  static std::vector<WidgetPtr> parseList(const std::vector<JsonValue> &docs);
  static WidgetPtr parse(const JsonObjectOrdered &m);
  static bool visibleAt(const Widget &w, const std::string &breakpoint);
  static int orderAt(const Widget &w, const std::string &breakpoint, int fallback);
};

struct Responses
{
  static constexpr int PROTOCOL = 1;
  static std::string nowStamp();

  static JsonValue viewportJson(const Viewport &vp, bool withSize = true);

  static std::string hello(const Viewport &vp = {});
  static std::string click(const std::string &screenId, const std::string &buttonId, const JsonValue &values, const Viewport &vp = {}, const std::string &t = "");
  static std::string change(const std::string &screenId, const std::string &widgetId, const JsonValue &value, const JsonValue &values, const Viewport &vp = {}, const std::string &t = "");
  static std::string custom(const std::string &screenId, const std::string &widgetId, const std::string &name, const JsonValue &data, const JsonValue &values, const Viewport &vp = {}, const std::string &t = "");
  static std::string mount(const std::string &screenId, const JsonValue &values, const Viewport &vp = {}, const std::string &t = "");
  static std::string unmount(const std::string &screenId, const JsonValue &values, const Viewport &vp = {}, const std::string &t = "");
  static std::string resize(const std::string &breakpoint, const JsonValue &values, const Viewport &vp = {}, const std::string &t = "");
  static std::string error(const std::string &screenId, const std::string &message, const JsonValue &values, const Viewport &vp = {}, const std::string &t = "");
  static std::string script(const JsonValue &data, const Viewport &vp = {}, const std::string &t = "");

  static std::string valueKey(const std::string &screenId, const std::string &widgetId);
  static JsonValue collectValues(const Screen &screen, const std::map<std::string, std::string> &stored);
};

} // namespace sm
