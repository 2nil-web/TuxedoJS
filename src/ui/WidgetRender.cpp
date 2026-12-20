#include "ui/WidgetRender.h"
#include "core/Base64.h"
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_JPEG_Image.H>
#include <FL/Fl_PNG_Image.H>
#include <FL/Fl_Progress.H>
#include <FL/Fl_SVG_Image.H>
#include <FL/Fl_Secret_Input.H>
#include <FL/Fl_Table_Row.H>
#include <FL/Fl_Tooltip.H>
#include <FL/fl_ask.H>
#include <FL/fl_draw.H>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ui
{

struct CtxOwner
{
  struct D
  {
    void *ptr = nullptr;
    void (*fn)(void *) = nullptr;
  };
  std::vector<D> deleters;
  template <typename T> T *add(T *p)
  {
    deleters.push_back({(void *)p, [](void *x) { delete static_cast<T *>(x); }});
    return p;
  }
  ~CtxOwner()
  {
    for (auto &d : deleters)
      if (d.fn && d.ptr)
        d.fn(d.ptr);
  }
};
static std::unique_ptr<CtxOwner> g_ctxOwner;
static CtxOwner &ctxOwner()
{
  if (!g_ctxOwner)
    g_ctxOwner = std::make_unique<CtxOwner>();
  return *g_ctxOwner;
}

static std::map<Fl_Widget *, std::pair<std::string, std::string>> g_focusMap;

void clearFocusMap()
{
  // Drop focus refs; widget objects may be deleted by caller after this.
  g_focusMap.clear();
}

void beginRenderContexts()
{
  // Replace callback contexts for the new widget tree. Call after old widgets
  // have been removed from FLTK parents.
  g_ctxOwner = std::make_unique<CtxOwner>();
}

std::pair<std::string, std::string> focusedWidgetId()
{
  Fl_Widget *f = Fl::focus();
  if (!f)
    return {};
  auto it = g_focusMap.find(f);
  if (it == g_focusMap.end())
    return {};
  return it->second;
}

void restoreFocus(const std::string &screenId, const std::string &widgetId)
{
  if (screenId.empty() || widgetId.empty())
    return;
  for (auto &kv : g_focusMap)
  {
    if (kv.second.first == screenId && kv.second.second == widgetId)
    {
      kv.first->take_focus();
      // Place cursor at end for inputs.
      if (auto *in = dynamic_cast<Fl_Input *>(kv.first))
      {
        in->insert_position(in->size());
      }
      return;
    }
  }
}

static Fl_Color windowBackground()
{
  return fl_rgb_color(0xee, 0xee, 0xee);
}
static Fl_Color dividerColor()
{
  return fl_rgb_color(0xcc, 0xcc, 0xcc);
}

// Fl_Box n'attrape pas les événements souris, donc tooltip() n'y fonctionne pas.
// On affiche donc un tooltip manuel au survol (ENTER/LEAVE) via Fl_Tooltip.
struct TooltipBox : Fl_Box
{
  std::string tip;
  bool shown = false;
  TooltipBox(int X, int Y, int W, int H, const char *l = nullptr) : Fl_Box(X, Y, W, H, l)
  {
  }
  void setTip(const std::string &s)
  {
    tip = s;
    tooltip(tip.empty() ? nullptr : tip.c_str());
  }
  int handle(int e) override
  {
    if (e == FL_ENTER)
    {
      if (!tip.empty())
      {
        Fl_Tooltip::enter(this);
        shown = true;
      }
      return 1;
    }
    if (e == FL_MOVE)
    {
      // Accepter MOVE pour garder le suivi hover.
      return 1;
    }
    if (e == FL_LEAVE)
    {
      if (shown)
      {
        Fl_Tooltip::exit(this);
        shown = false;
      }
      return 1;
    }
    if (e == FL_HIDE || e == FL_DEACTIVATE)
    {
      if (shown)
      {
        Fl_Tooltip::exit(this);
        shown = false;
      }
    }
    return Fl_Box::handle(e);
  }
};

struct BtnData
{
  std::string screenId;
  std::string widgetId;
  std::optional<std::string> confirm;
  ButtonCb cb;
};
static void btnCb(Fl_Widget *, void *u)
{
  auto *d = (BtnData *)u;
  if (!d)
    return;
  // Copier avant le callback : un handler JS peut dÃƒÂ©clencher un rebuild UI
  // qui dÃƒÂ©truit le widget/bouton et invalide ce contexte.
  BtnData data = *d;
  if (data.confirm)
  {
    std::string msg = data.confirm->empty() ? "Confirmer ?" : *data.confirm;
    if (fl_choice("%s", "Annuler", "OK", nullptr, msg.c_str()) != 1)
      return;
  }
  if (data.cb)
    data.cb(data.screenId, data.widgetId);
}
static Fl_Image *decodeIcon(const sm::IconRef &icon, int sz)
{
  try
  {
    if (icon.kind == sm::IconKind::PNG || icon.kind == sm::IconKind::JPEG || icon.kind == sm::IconKind::OTHER)
    {
      auto bytes = sm::Base64::decode(icon.data);
      if (bytes.empty())
        return nullptr;
      Fl_Image *img = nullptr;
      if (icon.kind == sm::IconKind::PNG)
      {
        img = new Fl_PNG_Image(nullptr, bytes.data(), (int)bytes.size());
      }
      else
      {
        img = new Fl_JPEG_Image(nullptr, bytes.data());
        if (img && img->fail())
        {
          delete img;
          img = nullptr;
        }
        if (!img)
          img = new Fl_PNG_Image(nullptr, bytes.data(), (int)bytes.size());
      }
      if (!img || img->fail())
      {
        delete img;
        return nullptr;
      }
      int iw = img->w() > 0 ? img->w() : sz;
      int ih = img->h() > 0 ? img->h() : sz;
      double scale = std::min((double)sz / (double)iw, (double)sz / (double)ih);
      int nw = std::max(1, (int)(iw * scale));
      int nh = std::max(1, (int)(ih * scale));
      Fl_Image *scaled = img->copy(nw, nh);
      delete img;
      return scaled ? scaled : nullptr;
    }
    std::string svg;
    if (icon.base64)
    {
      auto bytes = sm::Base64::decode(icon.data);
      svg.assign((const char *)bytes.data(), bytes.size());
    }
    else
    {
      svg = icon.data;
    }
    if (svg.empty())
      return nullptr;
    auto *img = new Fl_SVG_Image(nullptr, svg.c_str());
    if (img->fail())
    {
      delete img;
      return nullptr;
    }
    double iw = img->w() > 0 ? img->w() : sz;
    double ih = img->h() > 0 ? img->h() : sz;
    double scale = std::min((double)sz / iw, (double)sz / ih);
    int nw = std::max(1, (int)(iw * scale));
    int nh = std::max(1, (int)(ih * scale));
    img->proportional = true;
    img->resize(nw, nh);
    return img;
  }
  catch (...)
  {
    return nullptr;
  }
}

static Fl_Image *loadImageFile(const std::string &src, int sz)
{
  try
  {
    std::string path = src;
    if (path.rfind("file://", 0) == 0)
      path = path.substr(7);
    std::string lower = path;
    for (char &c : lower)
      c = (char)std::tolower((unsigned char)c);
    auto ends = [&](const char *ext) {
      size_t n = std::strlen(ext);
      return lower.size() >= n && lower.compare(lower.size() - n, n, ext) == 0;
    };
    if (ends(".svg"))
    {
      auto *img = new Fl_SVG_Image(path.c_str());
      if (img->fail())
      {
        delete img;
        return nullptr;
      }
      double iw = img->w() > 0 ? img->w() : sz;
      double ih = img->h() > 0 ? img->h() : sz;
      double scale = std::min((double)sz / iw, (double)sz / ih);
      img->proportional = true;
      img->resize(std::max(1, (int)(iw * scale)), std::max(1, (int)(ih * scale)));
      return img;
    }
    std::ifstream f(path, std::ios::binary);
    if (!f)
      return nullptr;
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (bytes.empty())
      return nullptr;
    Fl_Image *img = nullptr;
    if (ends(".png"))
    {
      img = new Fl_PNG_Image(nullptr, bytes.data(), (int)bytes.size());
    }
    else if (ends(".jpg") || ends(".jpeg"))
    {
      img = new Fl_JPEG_Image(nullptr, bytes.data());
    }
    else
    {
      return nullptr;
    }
    if (!img || img->fail())
    {
      delete img;
      return nullptr;
    }
    int iw = img->w() > 0 ? img->w() : sz;
    int ih = img->h() > 0 ? img->h() : sz;
    double scale = std::min((double)sz / (double)iw, (double)sz / (double)ih);
    Fl_Image *scaled = img->copy(std::max(1, (int)(iw * scale)), std::max(1, (int)(ih * scale)));
    delete img;
    return scaled;
  }
  catch (...)
  {
    return nullptr;
  }
}

class SimpleTable : public Fl_Table_Row
{
public:
  std::vector<std::string> cols_;
  std::vector<std::vector<std::string>> rows_;
  SimpleTable(int X, int Y, int W, int H) : Fl_Table_Row(X, Y, W, H)
  {
    end();
  }
  void draw_cell(TableContext ctx, int R, int C, int X, int Y, int W, int H) override
  {
    if (ctx == CONTEXT_STARTPAGE)
    {
      fl_font(FL_HELVETICA, 12);
    }
    std::string s;
    if (ctx == CONTEXT_COL_HEADER)
    {
      if (C >= 0 && C < (int)cols_.size())
        s = cols_[C];
    }
    else if (ctx == CONTEXT_CELL)
    {
      if (R >= 0 && R < (int)rows_.size() && C >= 0 && C < (int)rows_[R].size())
        s = rows_[R][C];
    }
    else
      return;
    fl_push_clip(X, Y, W, H);
    fl_color(ctx == CONTEXT_COL_HEADER ? FL_LIGHT2 : windowBackground());
    fl_rectf(X, Y, W, H);
    fl_color(FL_BLACK);
    if (ctx == CONTEXT_COL_HEADER)
      fl_font(FL_HELVETICA_BOLD, 12);
    else
      fl_font(FL_HELVETICA, 12);
    fl_draw(s.c_str(), X + 4, Y, W - 8, H, FL_ALIGN_LEFT);
    fl_color(dividerColor());
    fl_rect(X, Y, W, H);
    fl_pop_clip();
  }
};

struct WidgetCtx
{
  const sm::Screen &screen;
  ButtonCb onButton;
  ValueCb onValue;
  std::map<std::string, std::string> values;
  int x, w;
};

static int renderOne(const sm::WidgetPtr &w, WidgetCtx &ctx, int y);
static int renderWidgets(const std::vector<sm::WidgetPtr> &widgets, WidgetCtx &ctx, int y);
static int renderColumn(const std::vector<sm::WidgetPtr> &widgets, WidgetCtx &ctx, int y);

static std::string valueKey(const sm::Screen &s, const std::string &wid)
{
  return sm::Responses::valueKey(s.id, wid);
}

static int flowWidth(const sm::WidgetPtr &w, int available)
{
  constexpr int minWidth = 120;
  if (auto button = std::dynamic_pointer_cast<sm::ButtonW>(w))
    return std::min(available, std::max(80, (int)button->label.size() * 8 + 30));
  if (auto text = std::dynamic_pointer_cast<sm::TextW>(w))
    return std::min(available, std::max(minWidth, (int)text->text.size() * 8 + 16));
  if (auto image = std::dynamic_pointer_cast<sm::ImageW>(w))
    return std::min(available, std::max(minWidth, image->width > 0 ? image->width + 16 : 160));
  if (std::dynamic_pointer_cast<sm::CheckboxW>(w))
    return std::min(available, 260);
  if (auto in = std::dynamic_pointer_cast<sm::InputW>(w))
  {
    int iw = 320;
    if (!in->width.empty())
    {
      std::string s = in->width;
      while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
        s.pop_back();
      if (!s.empty() && s.back() == '%')
      {
        try
        {
          double p = std::stod(s.substr(0, s.size() - 1));
          iw = (int)std::lround(std::max(0.0, p) / 100.0 * std::max(0, available - 16));
        }
        catch (...)
        {
        }
      }
      else if (s.size() > 2 && s.substr(s.size() - 2) == "ch")
      {
        try
        {
          double n = std::stod(s.substr(0, s.size() - 2));
          int ch = (int)std::lround(fl_width("0") * n);
          iw = ch + 28;
        }
        catch (...)
        {
        }
      }
      else
      {
        std::string n = s;
        if (n.size() > 2 && n.substr(n.size() - 2) == "px")
          n = n.substr(0, n.size() - 2);
        try
        {
          iw = (int)std::lround(std::stod(n)) + 16;
        }
        catch (...)
        {
        }
      }
    }
    return std::min(available, std::max(minWidth, iw));
  }
  if (std::dynamic_pointer_cast<sm::SelectW>(w) || std::dynamic_pointer_cast<sm::ProgressW>(w))
    return std::min(available, 320);
  if (auto c = std::dynamic_pointer_cast<sm::ContainerW>(w))
    return (c->type == "column" || c->type == "stack") ? available : std::min(available, 420);
  if (std::dynamic_pointer_cast<sm::TableW>(w) || std::dynamic_pointer_cast<sm::KvW>(w))
    return std::min(available, 420);
  return std::min(available, 260);
}

static int renderOne(const sm::WidgetPtr &w, WidgetCtx &ctx, int y)
{
  const int pad = 8, innerW = ctx.w - pad * 2;
  if (auto bw = std::dynamic_pointer_cast<sm::ButtonW>(w))
  {
    int bwid = std::max(80, (int)bw->label.size() * 8 + 30);
    if (bw->grow)
      bwid = innerW;
    auto *btn = new Fl_Button(ctx.x + pad, y, bwid, 28);
    btn->copy_label(bw->label.c_str());
    if (bw->style == "danger")
      btn->color(fl_rgb_color(200, 60, 60));
    else if (bw->style == "secondary")
      btn->color(fl_rgb_color(220, 220, 230));
    btn->callback(btnCb, ctxOwner().add(new BtnData{ctx.screen.id, bw->id, bw->confirm, ctx.onButton}));
    if (bw->icon)
      if (Fl_Image *img = decodeIcon(*bw->icon, 18))
      {
        btn->image(img);
        btn->align(FL_ALIGN_IMAGE_NEXT_TO_TEXT);
      }
    return 36;
  }
  if (auto tw = std::dynamic_pointer_cast<sm::TextW>(w))
  {
    int h = 24;
    Fl_Font font = FL_HELVETICA;
    int sz = 13;
    Fl_Color col = FL_BLACK;
    if (tw->style == "title")
    {
      font = FL_HELVETICA_BOLD;
      sz = 18;
      h = 30;
    }
    else if (tw->style == "subtitle")
    {
      font = FL_HELVETICA_BOLD;
      sz = 15;
      h = 26;
    }
    else if (tw->style == "muted")
      col = FL_DARK2;
    else if (tw->style == "error")
      col = fl_rgb_color(180, 0, 0);
    else if (tw->style == "success")
      col = fl_rgb_color(0, 120, 0);
    else if (tw->style == "warning")
      col = fl_rgb_color(160, 90, 0);
    else if (tw->style == "code")
      font = FL_COURIER;
    auto *box = new Fl_Box(ctx.x + pad, y, innerW, h);
    box->copy_label(tw->text.c_str());
    box->labelfont(font);
    box->labelsize(sz);
    box->labelcolor(col);
    box->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_WRAP);
    return h + 4;
  }
  if (std::dynamic_pointer_cast<sm::DividerW>(w))
  {
    auto *b = new Fl_Box(ctx.x + pad, y + 4, innerW, 2);
    b->box(FL_FLAT_BOX);
    b->color(dividerColor());
    return 12;
  }
  if (auto tb = std::dynamic_pointer_cast<sm::TableW>(w))
  {
    int cols = std::max((int)tb->columns.size(), 0);
    for (auto &r : tb->rows)
      cols = std::max(cols, (int)r.size());
    if (cols < 1)
      cols = 1;
    int th = std::min(300, 28 + (int)tb->rows.size() * 24 + 28);
    auto *tbl = new SimpleTable(ctx.x + pad, y, innerW, th);
    tbl->cols_ = tb->columns;
    tbl->rows_ = tb->rows;
    tbl->cols(cols);
    tbl->rows((int)tb->rows.size());
    tbl->col_header(tb->columns.empty() ? 0 : 1);
    tbl->row_header(0);
    tbl->row_height_all(24);
    for (int c = 0; c < cols; c++)
      tbl->col_width(c, std::max(80, innerW / cols));
    return th + 8;
  }
  if (auto kv = std::dynamic_pointer_cast<sm::KvW>(w))
  {
    int startY = y;
    for (auto &[k, vv] : kv->items)
    {
      auto *kbox = new Fl_Box(ctx.x + pad, y, innerW / 3, 22);
      kbox->copy_label(k.c_str());
      kbox->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
      kbox->labelcolor(FL_DARK2);
      auto *vbox = new Fl_Box(ctx.x + pad + innerW / 3, y, innerW * 2 / 3, 22);
      vbox->copy_label(vv.c_str());
      vbox->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
      y += 24;
    }
    return y - startY + 4;
  }
  if (auto iw = std::dynamic_pointer_cast<sm::InputW>(w))
  {
    int startY = y;
    if (!iw->label.empty())
    {
      auto *lb = new Fl_Box(ctx.x + pad, y, innerW, 20);
      lb->copy_label(iw->label.c_str());
      lb->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
      y += 22;
    }
    int fieldW = innerW;
    if (!iw->width.empty())
    {
      std::string s = iw->width;
      while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
        s.pop_back();
      if (!s.empty() && s.back() == '%')
      {
        try
        {
          double p = std::stod(s.substr(0, s.size() - 1));
          fieldW = (int)std::lround(std::max(0.0, p) / 100.0 * innerW);
        }
        catch (...)
        {
        }
      }
      else if (s.size() > 2 && s.substr(s.size() - 2) == "ch")
      {
        try
        {
          double n = std::stod(s.substr(0, s.size() - 2));
          fieldW = (int)std::lround(fl_width("0") * n) + 12;
        }
        catch (...)
        {
        }
      }
      else
      {
        std::string n = s;
        if (n.size() > 2 && n.substr(n.size() - 2) == "px")
          n = n.substr(0, n.size() - 2);
        try
        {
          fieldW = (int)std::lround(std::stod(n));
        }
        catch (...)
        {
        }
      }
      fieldW = std::max(40, std::min(innerW, fieldW));
    }
    bool secret = iw->secret || iw->kind == "password";
    Fl_Input *in = secret ? (Fl_Input *)new Fl_Secret_Input(ctx.x + pad, y, fieldW, 28) : new Fl_Input(ctx.x + pad, y, fieldW, 28);
    std::string k = valueKey(ctx.screen, iw->id);
    auto it = ctx.values.find(k);
    in->value(it != ctx.values.end() ? it->second.c_str() : iw->defaultValue.c_str());
    g_focusMap[in] = {ctx.screen.id, iw->id};
    struct ICtx
    {
      ValueCb cb;
      std::string sid;
      std::string id;
      Fl_Input *in;
    };
    auto *ic = ctxOwner().add(new ICtx{ctx.onValue, ctx.screen.id, iw->id, in});
    in->callback(
        [](Fl_Widget *, void *u) {
          auto *c = (ICtx *)u;
          if (!c)
            return;
          auto cb = c->cb;
          auto sid = c->sid;
          auto id = c->id;
          std::string val = c->in->value();
          if (cb)
            cb(sid, id, val, false);
        },
        ic);
    in->when(FL_WHEN_CHANGED);
    return y - startY + 34;
  }
  if (auto sw = std::dynamic_pointer_cast<sm::SelectW>(w))
  {
    int startY = y;
    if (!sw->label.empty())
    {
      auto *lb = new Fl_Box(ctx.x + pad, y, innerW, 20);
      lb->copy_label(sw->label.c_str());
      lb->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
      y += 22;
    }
    auto *ch = new Fl_Choice(ctx.x + pad, y, innerW, 28);
    int sel = 0, idx = 0;
    std::string k = valueKey(ctx.screen, sw->id);
    std::string cur = ctx.values.count(k) ? ctx.values[k] : sw->effectiveDefault();
    for (auto &o : sw->options)
    {
      ch->add(o.label.c_str());
      if (o.value == cur)
        sel = idx;
      idx++;
    }
    if (!sw->options.empty())
      ch->value(sel);
    g_focusMap[ch] = {ctx.screen.id, sw->id};
    struct SCtx
    {
      ValueCb cb;
      std::string sid;
      std::string id;
      Fl_Choice *ch;
      std::shared_ptr<sm::SelectW> sw;
    };
    auto *sc = ctxOwner().add(new SCtx{ctx.onValue, ctx.screen.id, sw->id, ch, sw});
    ch->callback(
        [](Fl_Widget *, void *u) {
          auto *c = (SCtx *)u;
          if (!c)
            return;
          int i = c->ch->value();
          auto cb = c->cb;
          auto sid = c->sid;
          auto id = c->id;
          auto swp = c->sw;
          if (cb && i >= 0 && i < (int)swp->options.size())
            cb(sid, id, swp->options[i].value, true);
        },
        sc);
    return y - startY + 34;
  }
  if (auto cw = std::dynamic_pointer_cast<sm::CheckboxW>(w))
  {
    auto *cbw = new Fl_Check_Button(ctx.x + pad, y, innerW, 24);
    cbw->copy_label(cw->label.c_str());
    std::string k = valueKey(ctx.screen, cw->id);
    bool val = cw->defaultValue;
    if (ctx.values.count(k))
      val = (ctx.values[k] == "true" || ctx.values[k] == "1");
    cbw->value(val ? 1 : 0);
    g_focusMap[cbw] = {ctx.screen.id, cw->id};
    struct CCtx
    {
      ValueCb cb;
      std::string sid;
      std::string id;
      Fl_Check_Button *cbw;
    };
    auto *cc = ctxOwner().add(new CCtx{ctx.onValue, ctx.screen.id, cw->id, cbw});
    cbw->callback(
        [](Fl_Widget *, void *u) {
          auto *c = (CCtx *)u;
          if (!c)
            return;
          auto cb = c->cb;
          auto sid = c->sid;
          auto id = c->id;
          int v = c->cbw->value();
          if (cb)
            cb(sid, id, v ? "true" : "false", true);
        },
        cc);
    return 30;
  }
  if (auto pw = std::dynamic_pointer_cast<sm::ProgressW>(w))
  {
    int startY = y;
    if (!pw->label.empty() || !pw->text.empty())
    {
      std::string lbl = pw->label;
      if (!pw->text.empty())
      {
        if (!lbl.empty())
          lbl += " - ";
        lbl += pw->text;
      }
      auto *b = new Fl_Box(ctx.x + pad, y, innerW, 20);
      b->copy_label(lbl.c_str());
      b->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
      y += 22;
    }
    auto *pr = new Fl_Progress(ctx.x + pad, y, innerW, 20);
    pr->minimum(0);
    pr->maximum(1);
    if (pw->fraction)
      pr->value(*pw->fraction);
    else
      pr->value(0);
    return y - startY + 28;
  }
  if (auto im = std::dynamic_pointer_cast<sm::ImageW>(w))
  {
    const int sz = im->width > 0 ? std::min(std::max(im->width, 16), 512) : 48;
    Fl_Image *img = nullptr;
    if (im->icon)
      img = decodeIcon(*im->icon, sz);
    else
      img = loadImageFile(im->src, sz);
    if (img)
    {
      auto *box = new TooltipBox(ctx.x + pad, y, std::min(img->w(), innerW), std::max(img->h(), 16));
      box->image(img);
      if (!im->alt.empty())
        box->setTip(im->alt);
      return std::max(img->h(), 16) + 8;
    }
    if (!im->alt.empty())
    {
      auto *box = new Fl_Box(ctx.x + pad, y, innerW, 22);
      box->copy_label(im->alt.c_str());
      box->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
      return 26;
    }
    return 4;
  }
  if (auto cw = std::dynamic_pointer_cast<sm::ContainerW>(w))
  {
    const int startY = y;
    if (!cw->label.empty())
    {
      auto *lb = new Fl_Box(ctx.x + pad, y, innerW, 20);
      lb->copy_label(cw->label.c_str());
      lb->labelfont(FL_HELVETICA_BOLD);
      lb->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
      y += 22;
    }
    auto *group = new Fl_Group(ctx.x + pad, y, innerW, 1);
    group->resizable(nullptr);
    group->box(FL_NO_BOX);
    group->begin();
    int h = (cw->type == "column" || cw->type == "stack") ? renderColumn(cw->children, ctx, y) : renderWidgets(cw->children, ctx, y);
    group->end();
    group->size(innerW, std::max(1, h - y));
    return (h - startY) + 6;
  }
  if (auto uw = std::dynamic_pointer_cast<sm::UnknownW>(w))
  {
    std::string lbl = std::string("(element inconnu: ") + uw->type + ")";
    auto *b = new Fl_Box(ctx.x + pad, y, innerW, 22);
    b->copy_label(lbl.c_str());
    b->labelcolor(FL_DARK2);
    b->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
    return 26;
  }
  return 4;
}

static int renderColumn(const std::vector<sm::WidgetPtr> &widgets, WidgetCtx &ctx, int y)
{
  const int gap = 8;
  bool first = true;
  for (const auto &w : widgets)
  {
    if (!first)
      y += gap;
    y += renderOne(w, ctx, y);
    first = false;
  }
  return y;
}

static int renderWidgets(const std::vector<sm::WidgetPtr> &widgets, WidgetCtx &ctx, int y)
{
  const int gap = 8;
  const int left = ctx.x + 8;
  const int right = ctx.x + ctx.w - 8;
  const int lineW = std::max(0, right - left);

  struct RowItem
  {
    sm::WidgetPtr w;
    int baseW = 0;
  };
  std::vector<RowItem> row;
  int rowBaseSum = 0;

  auto flushRow = [&]() {
    if (row.empty())
      return;
    int remaining = lineW - rowBaseSum - gap * ((int)row.size() - 1);
    if (remaining < 0)
      remaining = 0;
    int growCount = 0;
    for (auto &it : row)
      if (it.w->grow)
        growCount++;
    int extra = (growCount > 0) ? (remaining / growCount) : 0;
    int rem = (growCount > 0) ? (remaining % growCount) : 0;
    int x = left;
    int rowHeight = 0;
    for (auto &it : row)
    {
      int w = it.baseW;
      if (it.w->grow)
      {
        w += extra;
        if (rem-- > 0)
          w += 1;
      }
      if (w < 80)
        w = std::min(80, lineW);
      if (x != left && x + w > right)
        w = std::max(80, right - x);
      WidgetCtx itemCtx = ctx;
      itemCtx.x = x - 8;
      itemCtx.w = w + 16;
      rowHeight = std::max(rowHeight, renderOne(it.w, itemCtx, y));
      x += w + gap;
    }
    if (rowHeight > 0)
      y += rowHeight;
    row.clear();
    rowBaseSum = 0;
  };

  for (const auto &w : widgets)
  {
    if (std::dynamic_pointer_cast<sm::DividerW>(w))
    {
      flushRow();
      y += renderOne(w, ctx, y);
      continue;
    }
    const int width = flowWidth(w, lineW);
    const int needed = row.empty() ? width : (rowBaseSum + gap * (int)row.size() + width);
    if (!row.empty() && needed > lineW)
      flushRow();
    row.push_back(RowItem{w, width});
    rowBaseSum += width;
  }
  flushRow();
  return y;
}

int renderScreen(Fl_Group *, const sm::Screen &screen, int x, int y, int W, ButtonCb onButton, ValueCb onValue, const std::map<std::string, std::string> &storedValues)
{
  int pad = kScreenCardPadding;
  auto *card = new Fl_Group(x, y, W, 10000);
  card->box(FL_NO_BOX);
  card->color(windowBackground());
  card->begin();
  int curY = y + pad;
  if (screen.title || screen.icon)
  {
    int ix = x + pad;
    if (screen.icon)
      if (Fl_Image *img = decodeIcon(*screen.icon, 28))
      {
        auto *ib = new Fl_Box(ix, curY, 32, 32);
        ib->image(img);
        ix += 36;
      }
    if (screen.title)
    {
      auto *t = new Fl_Box(ix, curY, W - pad * 2 - (ix - x - pad), 28);
      t->copy_label(screen.title->c_str());
      t->labelfont(FL_HELVETICA_BOLD);
      t->labelsize(16);
      t->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
    }
    curY += 36;
  }
  std::map<std::string, std::string> values;
  // Defaults du document, puis valeurs live du store (source de vÃƒÂ©ritÃƒÂ©).
  std::function<void(const sm::WidgetPtr &)> collect = [&](const sm::WidgetPtr &w) {
    if (auto iw = std::dynamic_pointer_cast<sm::InputW>(w))
      values[valueKey(screen, iw->id)] = iw->defaultValue;
    else if (auto sw = std::dynamic_pointer_cast<sm::SelectW>(w))
      values[valueKey(screen, sw->id)] = sw->effectiveDefault();
    else if (auto cw = std::dynamic_pointer_cast<sm::CheckboxW>(w))
      values[valueKey(screen, cw->id)] = cw->defaultValue ? "true" : "false";
    else if (auto cont = std::dynamic_pointer_cast<sm::ContainerW>(w))
      for (auto &c : cont->children)
        collect(c);
  };
  for (auto &w : screen.widgets)
    collect(w);
  for (const auto &kv : storedValues)
  {
    if (kv.first.rfind(screen.id + "/", 0) == 0)
      values[kv.first] = kv.second;
  }

  WidgetCtx ctx{screen, onButton, onValue, values, x, W};
  curY = renderWidgets(screen.widgets, ctx, curY);
  curY += pad;
  card->end();
  card->resizable(nullptr);
  card->size(W, curY - y);
  return curY - y;
}

} // namespace ui
