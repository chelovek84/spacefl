// widgets.cpp - see widgets.h
#include "widgets.h"

#include "icons.h"

#include <FL/Fl.H>
#include <FL/Fl_Tooltip.H>
#include <FL/fl_draw.H>
#include <FL/fl_utf8.h>
#include <dirent.h>
#include <glib.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

int fs = 13;

namespace color {
Fl_Color bg, chrome, tabbar, tab_on, tab_text, line, text, muted, accent, sel, hover, band, danger, error;
}

void set_dark(bool on) {
  struct Pair { Fl_Color *c; unsigned light, dark; };
  static const Pair all[] = {
      {&color::bg, 0xffffff, 0x1f2228},       {&color::chrome, 0xf6f5f4, 0x262a31},
      {&color::tabbar, 0xe1dedb, 0x1a1d22},   {&color::tab_on, 0xebe9e7, 0x2f343d},
      {&color::tab_text, 0x464646, 0x9aa0ab}, {&color::line, 0xcdc7c2, 0x3d434e},
      {&color::text, 0x1a1a1a, 0xd0d4da},     {&color::muted, 0x777672, 0x8f96a2},
      {&color::accent, 0x3584e4, 0x6ea4dc},   {&color::sel, 0x3584e4, 0x34588a},
      {&color::hover, 0xeceae8, 0x2c313a},    {&color::band, 0xd3e4f9, 0x2b4263},
      {&color::danger, 0xc01c28, 0xa83a42},   {&color::error, 0xc01c28, 0xe58a8a},
  };
  for (auto &p : all) *p.c = (Fl_Color)((on ? p.dark : p.light) << 8);
  auto rgb = [](Fl_Color c, auto fn) { uchar r, g, b; Fl::get_color(c, r, g, b); fn(r, g, b); };
  rgb(color::chrome, [](uchar r, uchar g, uchar b) { Fl::background(r, g, b); });
  rgb(color::bg, [](uchar r, uchar g, uchar b) { Fl::background2(r, g, b); });
  rgb(color::text, [](uchar r, uchar g, uchar b) { Fl::foreground(r, g, b); });
  rgb(color::sel, [](uchar r, uchar g, uchar b) { Fl::set_color(FL_SELECTION_COLOR, r, g, b); });
  // Menu dividers use two shades of gray that suit light backgrounds only.
  if (on) for (Fl_Color c : {FL_LIGHT3, FL_DARK3}) rgb(color::line, [c](uchar r, uchar g, uchar b) { Fl::set_color(c, r, g, b); });
  Fl_Tooltip::color(color::chrome);
  Fl_Tooltip::textcolor(color::text);
}
using std::max;
using std::min;

std::string ellipsize(const std::string &s, int w) {
  if (fl_width(s.c_str()) <= w) return s;
  static const std::string dots = "\xE2\x80\xA6";
  std::vector<int> cuts;
  for (int i = 0; i < (int)s.size(); i += max(1, fl_utf8len1(s[i]))) cuts.push_back(i);
  int lo = 0, hi = (int)cuts.size() - 1, room = w - (int)fl_width(dots.c_str());
  while (lo < hi) {
    int mid = (lo + hi + 1) / 2;
    if (fl_width(s.c_str(), cuts[mid]) <= room) lo = mid; else hi = mid - 1;
  }
  return s.substr(0, cuts[lo]) + dots;
}

// "@" is markup for fl_draw() unless told otherwise.
static void text(const std::string &s, int x, int base) { fl_draw(s.c_str(), (int)s.size(), x, base); }
static int baseline(int y, int h) { return y + (h + fl_height()) / 2 - fl_descent(); }
static void fill(Fl_Color c, int x, int y, int w, int h) { fl_color(c); fl_rectf(x, y, w, h); }
static void cross(int cx, int cy, int r) {
  fl_line_style(FL_SOLID, 2);
  fl_line(cx - r, cy - r, cx + r, cy + r);
  fl_line(cx - r, cy + r, cx + r, cy - r);
  fl_line_style(0);
}

// ---------------------------------------------------------------- ToolButton

ToolButton::ToolButton(const char *ic, const char *tip, std::function<void()> fn)
    : Fl_Button(0, 0, 34, 34), icon_(ic), fn_(std::move(fn)) {
  tooltip(tip);
  visible_focus(0);
  callback([](Fl_Widget *w, void *) { ((ToolButton *)w)->fn_(); });
}

void ToolButton::draw() {
  fill(color::chrome, x(), y(), w(), h());
  if (active() && (hover_ || value())) {
    fl_color(value() ? color::line : color::hover);
    fl_rounded_rectf(x(), y(), w(), h(), 5);
  }
  if (Fl_Image *im = icon({icon_}, 24, !active())) im->draw(x() + (w() - 24) / 2, y() + (h() - 24) / 2);
}

int ToolButton::handle(int e) {
  if (e == FL_ENTER || e == FL_LEAVE) { hover_ = e == FL_ENTER; redraw(); }
  if (e == FL_DEACTIVATE) hover_ = false;
  return Fl_Button::handle(e);
}

// ---------------------------------------------------------------- Location

Location::Location() : Fl_Input(0, 0, 100, 34) {
  box(FL_FLAT_BOX);
  textsize(fs);
  when(0);
  restyle();
}

void Location::restyle() {
  color(color::bg);
  textcolor(color::text);
  cursor_color(color::text);
  selection_color(color::sel);
  redraw();
}

void Location::set_path(const std::string &p) {
  path_ = p == "/" ? p : p + "/";
  if (Fl::focus() != this) value(path_.c_str());
}

void Location::draw() {
  // While typing, FLTK repaints only the changed part of the text. Painting
  // the background then would wipe the rest of it.
  if (damage() & FL_DAMAGE_ALL) {
    fill(color::chrome, x(), y(), w(), h());
    fl_color(Fl::focus() == this ? color::accent : color::line);
    fl_rounded_rectf(x(), y(), w(), h(), 5);
    fl_color(color::bg);
    fl_rounded_rectf(x() + 1, y() + 1, w() - 2, h() - 2, 4);
    if (Fl_Image *im = icon({"folder"}, 16)) im->draw(x() + 8, y() + (h() - 16) / 2);
  }
  drawtext(x() + 28, y() + 2, w() - 34, h() - 4);
}

void Location::complete() {
  std::string v = value();
  if (!v.empty() && v[0] == '~') v = home() + v.substr(1);
  size_t sl = v.rfind('/');
  if (sl == std::string::npos) return;
  std::string dir = v.substr(0, sl + 1), part = v.substr(sl + 1), best;
  int hits = 0;
  if (DIR *d = opendir(dir.c_str())) {
    while (dirent *de = readdir(d)) {
      std::string n = de->d_name;
      if (n == "." || n == ".." || n.compare(0, part.size(), part) || !is_dir(dir + n)) continue;
      if (!hits++) best = n;
      else {
        size_t k = 0;
        while (k < best.size() && k < n.size() && best[k] == n[k]) k++;
        while (k && (best[k] & 0xC0) == 0x80) k--;  // stay on a character boundary
        best.resize(k);
      }
    }
    closedir(d);
  }
  if (!hits) return;
  value((dir + best + (hits == 1 ? "/" : "")).c_str());
  insert_position(size());
}

int Location::handle(int e) {
  if (e == FL_KEYBOARD) {
    int k = Fl::event_key();
    if (k == FL_Tab && !Fl::event_state(FL_CTRL)) { complete(); return 1; }
    if (k == FL_Escape) { value(path_.c_str()); on_leave(); return 1; }
    if (k == FL_Enter || k == FL_KP_Enter) {
      std::string v = value();
      if (!v.empty() && v[0] == '~') v = home() + v.substr(1);
      while (v.size() > 1 && v.back() == '/') v.pop_back();
      on_go(v);
      return 1;
    }
  }
  int r = Fl_Input::handle(e);
  // While typing a path, editing keys must never reach the files.
  if (e == FL_KEYBOARD) {
    int k = Fl::event_key();
    if (k == FL_Delete || k == FL_Insert || k == FL_F + 2 || (Fl::event_state(FL_CTRL) && strchr("xcvz", k < 128 ? k : ' ') && k)) return 1;
  }
  if (e == FL_UNFOCUS) value(path_.c_str());
  if (e == FL_FOCUS || e == FL_UNFOCUS) redraw();
  return r;
}

// ---------------------------------------------------------------- TabBar

TabBar::TabBar() : Fl_Widget(0, 0, 10, 37) {}

std::vector<int> TabBar::widths() const {
  fl_font(FL_HELVETICA, fs);
  std::vector<int> r;
  for (auto &t : *tabs) r.push_back(min(220, (int)fl_width(base_of(t->path).c_str())) + 72);
  return r;
}

int TabBar::at(int mx, bool *on_x) const {
  int tx = x() + 8 - scroll_;
  auto ws = widths();
  for (int i = 0; i < (int)ws.size(); i++) {
    if (mx >= tx && mx < tx + ws[i]) {
      if (on_x) *on_x = mx > tx + ws[i] - 32 && mx < tx + ws[i] - 8;
      return i;
    }
    tx += ws[i];
  }
  return -1;
}

void TabBar::reveal() {
  auto ws = widths();
  int left = 0, total = 16;
  for (int i = 0; i < (int)ws.size(); i++) { if (i < current) left += ws[i]; total += ws[i]; }
  if (current < (int)ws.size()) {
    scroll_ = min(scroll_, left);
    scroll_ = max(scroll_, left + ws[current] + 16 - w());
  }
  scroll_ = max(0, min(scroll_, total - w()));
  redraw();
}

void TabBar::resize(int X, int Y, int W, int H) {
  Fl_Widget::resize(X, Y, W, H);
  if (tabs) reveal();
}

void TabBar::draw() {
  fl_push_clip(x(), y(), w(), h());
  fill(color::tabbar, x(), y(), w(), h());
  fill(color::line, x(), y() + h() - 1, w(), 1);
  auto ws = widths();
  int tx = x() + 8 - scroll_;
  for (int i = 0; i < (int)ws.size(); i++) {
    bool on = i == current;
    if (on || i == hover_) fill(on ? color::tab_on : fl_color_average(color::tab_on, color::tabbar, 0.5f), tx, y(), ws[i], h() - 1);
    if (on) fill(focused ? color::accent : color::muted, tx, y() + h() - 4, ws[i], 4);
    fl_color(on ? color::text : color::tab_text);
    fl_font(FL_HELVETICA, fs);
    text(ellipsize(base_of((*tabs)[i]->path), ws[i] - 72 + 1), tx + 16, baseline(y(), h() - 2));
    int cx = tx + ws[i] - 20, cy = y() + h() / 2 - 1;
    bool hot = i == hover_ && hover_close_;
    if (hot) { fl_color(color::line); fl_rounded_rectf(cx - 9, cy - 9, 19, 19, 4); }
    fl_color(hot ? color::text : color::muted);
    cross(cx, cy, 3);
    tx += ws[i];
  }
  fl_pop_clip();
}

int TabBar::handle(int e) {
  bool on_x = false;
  int i = e == FL_ENTER || e == FL_MOVE || e == FL_PUSH || e == FL_DRAG || e == FL_RELEASE ? at(Fl::event_x(), &on_x) : -1;
  switch (e) {
    case FL_ENTER:
    case FL_MOVE:
      if (i != hover_ || on_x != hover_close_) {
        hover_ = i; hover_close_ = on_x;
        copy_tooltip(i >= 0 ? (*tabs)[i]->path.c_str() : nullptr);
        redraw();
      }
      return 1;
    case FL_LEAVE: hover_ = -1; redraw(); return 1;
    case FL_MOUSEWHEEL: {
      auto ws = widths();
      int total = 16;
      for (int v : ws) total += v;
      scroll_ = max(0, min(scroll_ + (Fl::event_dy() + Fl::event_dx()) * 60, total - w()));
      redraw();
      return 1;
    }
    case FL_PUSH:
      drag_ = close_down_ = -1;
      if (i < 0) { if (Fl::event_clicks() && Fl::event_button() == 1) { Fl::event_clicks(0); on_new(); } return 1; }
      if (Fl::event_button() == 2 || (Fl::event_button() == 1 && on_x)) { close_down_ = i; return 1; }
      on_select(i);
      if (Fl::event_button() == 3) on_menu(i);
      else drag_ = i;
      return 1;
    case FL_DRAG:
      if (drag_ >= 0 && i >= 0 && i != drag_) {
        // Swap only when past the neighbour's middle would not swap right back.
        auto ws = widths();
        int left = x() + 8 - scroll_;
        for (int k = 0; k < i; k++) left += ws[k];
        bool ok = i > drag_ ? Fl::event_x() > left + ws[i] - ws[drag_] : Fl::event_x() < left + ws[drag_];
        if (ok) {
          TabPtr t = (*tabs)[drag_];
          tabs->erase(tabs->begin() + drag_);
          tabs->insert(tabs->begin() + i, t);
          drag_ = current = i;
          on_moved();
          redraw();
        }
      }
      return 1;
    case FL_RELEASE: {
      int c = close_down_;
      close_down_ = drag_ = -1;
      if (c >= 0 && c == i) on_close(c);
      return 1;
    }
  }
  return Fl_Widget::handle(e);
}

// ---------------------------------------------------------------- FileView

static const int ROW = 38, ICON = 32, TOP = 4, LEFT = 4, MAX_TEXT = 420;
static const int DROW = 28, DICON = 24, HEAD = 27, BAR = 12;  // details

int FileView::ox() const { return x() - (opt.details ? 0 : tab->scroll); }
int FileView::oy() const { return y() + (opt.details ? HEAD - tab->scroll : 0); }
int FileView::body_h() const { return max(1, h() - HEAD); }

void FileView::header(int xs[4], int ws[4]) const {
  int right = x() + w() - (bar_->visible() ? BAR : 0);
  ws[BY_DATE] = 150;
  ws[BY_TYPE] = w() < 640 ? 0 : 230;
  ws[BY_SIZE] = 100;
  xs[BY_DATE] = right - ws[BY_DATE];
  xs[BY_TYPE] = xs[BY_DATE] - ws[BY_TYPE];
  xs[BY_SIZE] = xs[BY_TYPE] - ws[BY_SIZE];
  xs[BY_NAME] = x();
  ws[BY_NAME] = xs[BY_SIZE] - x();
}

FileView::FileView() : Fl_Group(0, 0, 10, 10) {
  bar_ = new Fl_Scrollbar(0, 0, 10, 12);
  bar_->type(FL_HORIZONTAL);
  bar_->box(FL_FLAT_BOX);
  bar_->slider(FL_FLAT_BOX);
  restyle();
  bar_->callback([](Fl_Widget *w, void *d) {
    FileView *v = (FileView *)d;
    if (v->tab) v->tab->scroll = ((Fl_Scrollbar *)w)->value();
    v->redraw();
  }, this);
  bar_->hide();
  end();
  resizable(nullptr);
}

void FileView::restyle() {
  bar_->color(color::chrome);
  bar_->selection_color(color::line);
  bar_->labelcolor(color::muted);
  redraw();
}

void FileView::resize(int X, int Y, int W, int H) {
  Fl_Widget::resize(X, Y, W, H);
  layout();
}

void FileView::set_tab(TabPtr t) {
  tab = std::move(t);
  hover_ = -1;
  band_ = false;
  typed_.clear();
  changed();
}

void FileView::changed() {
  hover_ = push_ = -1;
  drop_ = -2;
  band_ = false;
  layout();
  redraw();
}

void FileView::layout() {
  if (!tab) return;
  fl_font(FL_HELVETICA, fs);
  for (int i : tab->view) {
    Entry &e = tab->all[i];
    if (e.tw < 0) e.tw = min(MAX_TEXT, (int)fl_width(e.name.c_str()) + 1);
  }
  int n = (int)tab->view.size();
  if (opt.details) {
    rows_ = max(1, n);
    col_x_.assign({LEFT, w()});
    content_w_ = w();
    int total = n * DROW + 4;
    bool need = total > body_h();
    tab->scroll = need ? max(0, min(tab->scroll, total - body_h())) : 0;
    if (need) {
      bar_->type(FL_VERTICAL);
      bar_->resize(x() + w() - BAR, y() + HEAD, BAR, body_h());
      bar_->value(tab->scroll, body_h(), 0, total);
      bar_->linesize(DROW * 3);
      bar_->show();
    } else {
      bar_->hide();
    }
    return;
  }
  bar_->type(FL_HORIZONTAL);
  auto flow = [&](int height) {
    rows_ = max(1, (height - TOP) / ROW);
    col_x_.assign(1, LEFT);
    for (int i = 0; i < n; i += rows_) {
      int widest = 24;
      for (int k = i; k < min(n, i + rows_); k++) widest = max(widest, tab->all[tab->view[k]].tw);
      col_x_.push_back(col_x_.back() + ICON + 14 + widest);
    }
    content_w_ = col_x_.back() + LEFT;
  };
  flow(h());
  bool need = content_w_ > w();
  if (need) flow(h() - 12);
  tab->scroll = need ? max(0, min(tab->scroll, content_w_ - w())) : 0;
  if (need) {
    bar_->resize(x(), y() + h() - 12, w(), 12);
    bar_->value(tab->scroll, w(), 0, content_w_);
    bar_->linesize(120);
    bar_->show();
  } else {
    bar_->hide();
  }
}

void FileView::cell(int i, int &cx, int &cy, int &cw) const {
  if (opt.details) {
    cx = LEFT;
    cy = i * DROW;
    cw = w() - 2 * LEFT - (bar_->visible() ? BAR : 0);
    return;
  }
  cx = col_x_[i / rows_];
  cy = TOP + (i % rows_) * ROW;
  cw = ICON + 8 + tab->all[tab->view[i]].tw;
}

int FileView::at(int mx, int my) const {
  if (!tab || col_x_.size() < 2) return -1;
  if (opt.details) {
    int i = my - oy();
    if (my < y() + HEAD || i < 0 || mx > x() + w() - (bar_->visible() ? BAR : 0)) return -1;
    return i / DROW < (int)tab->view.size() ? i / DROW : -1;
  }
  mx += tab->scroll - x();
  my -= y() + TOP;
  if (my < 0 || my / ROW >= rows_ || mx < LEFT || mx >= col_x_.back()) return -1;
  int c = int(std::upper_bound(col_x_.begin(), col_x_.end(), mx) - col_x_.begin()) - 1;
  int i = c * rows_ + my / ROW;
  if (i >= (int)tab->view.size()) return -1;
  int cx, cy, cw;
  cell(i, cx, cy, cw);
  return mx < cx + cw ? i : -1;
}

void FileView::draw_icon(const Entry &e, int X, int Y, int size) {
  std::vector<std::string> names = e.icons;
  names.push_back(e.dir ? "folder" : "text-x-generic");
  if (Fl_Image *im = icon(names, size, e.hidden() || is_cut(join(tab->path, e.name)))) im->draw(X, Y);
  const char *mark = e.denied ? "emblem-unreadable" : e.link ? "emblem-symbolic-link" : nullptr;
  if (mark) if (Fl_Image *im = icon({mark}, 16)) im->draw(X + size - 16, Y + size - 16);
}

void FileView::draw_details() {
  int xs[4], ws[4], n = (int)tab->view.size();
  header(xs, ws);
  int right = x() + w() - (bar_->visible() ? BAR : 0);
  fl_push_clip(x(), y() + HEAD, right - x(), body_h());
  int first = tab->scroll / DROW, last = min(n - 1, (tab->scroll + body_h()) / DROW);
  for (int i = first; i <= last; i++) {
    const Entry &e = tab->all[tab->view[i]];
    int Y = oy() + i * DROW, base = baseline(Y, DROW);
    if (e.sel || i == hover_) fill(e.sel ? color::sel : color::hover, x(), Y, right - x(), DROW);
    if (i == tab->cursor && Fl::focus() == this && !e.sel) { fl_color(color::line); fl_rect(x(), Y, right - x(), DROW); }
    draw_icon(e, x() + LEFT + 2, Y + (DROW - DICON) / 2, DICON);
    fl_color(e.sel ? FL_WHITE : color::text);
    int tx = x() + LEFT + DICON + 8;
    text(ellipsize(e.name, xs[BY_SIZE] - tx - 8), tx, base);
    fl_color(e.sel ? FL_WHITE : color::muted);
    if (!e.dir) {
      std::string s = human(e.size);
      text(s, xs[BY_SIZE] + ws[BY_SIZE] - 16 - (int)fl_width(s.c_str()), base);
    }
    if (ws[BY_TYPE]) text(ellipsize(describe(e.type), ws[BY_TYPE] - 16), xs[BY_TYPE] + 4, base);
    char buf[32];
    time_t when = e.mtime;
    strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", localtime(&when));
    text(buf, xs[BY_DATE] + 4, base);
  }
  fl_pop_clip();
  fill(color::chrome, x(), y(), w(), HEAD - 1);
  fill(color::line, x(), y() + HEAD - 1, w(), 1);
  const char *names[] = {"Name", "Size", "Type", "Date modified"};
  for (int c = 0; c < 4; c++) {
    if (!ws[c]) continue;
    int tw = (int)fl_width(names[c]);
    int tx = c == BY_NAME ? x() + LEFT + DICON + 8 : c == BY_SIZE ? xs[c] + ws[c] - 16 - tw : xs[c] + 4;
    fl_color(color::text);
    text(names[c], tx, baseline(y(), HEAD - 1));
    if (opt.sort != c) continue;
    int ax = c == BY_SIZE ? tx - 14 : tx + tw + 6, ay = y() + HEAD / 2, d = opt.desc ? -2 : 2;
    fl_polygon(ax, ay + d, ax + 8, ay + d, ax + 4, ay - d);
  }
}

void FileView::draw() {
  fl_push_clip(x(), y(), w(), h());
  fill(color::bg, x(), y(), w(), h());
  if (!tab) { fl_pop_clip(); return; }
  fl_font(FL_HELVETICA, fs);
  int n = (int)tab->view.size();
  if (opt.details) draw_details();
  else for (int c = 0; c + 1 < (int)col_x_.size(); c++) {
    if (col_x_[c + 1] < tab->scroll) continue;
    if (col_x_[c] > tab->scroll + w()) break;
    for (int i = c * rows_; i < min(n, (c + 1) * rows_); i++) {
      const Entry &e = tab->all[tab->view[i]];
      int cx, cy, cw;
      cell(i, cx, cy, cw);
      cx += x() - tab->scroll;
      cy += y();
      if (e.sel) { fl_color(color::sel); fl_rounded_rectf(cx - 1, cy + 1, cw + 4, ROW - 2, 4); }
      else if (i == hover_) { fl_color(color::hover); fl_rounded_rectf(cx - 1, cy + 1, cw + 4, ROW - 2, 4); }
      if (i == tab->cursor && Fl::focus() == this && !e.sel) {
        fl_color(color::line);
        fl_rounded_rect(cx - 1, cy + 1, cw + 4, ROW - 2, 4);
      }
      draw_icon(e, cx, cy + (ROW - ICON) / 2, ICON);
      fl_color(e.sel ? FL_WHITE : color::text);
      text(e.tw >= MAX_TEXT ? ellipsize(e.name, MAX_TEXT) : e.name, cx + ICON + 4, baseline(cy, ROW));
    }
  }
  if (drop_ >= -1) {  // where a drop would go
    int X = x() + 1, Y = y() + 1, W = w() - 2, H = h() - 2;
    if (drop_ >= 0 && drop_ < n) { cell(drop_, X, Y, W); X += ox() - 2; Y += oy(); W += 5; H = opt.details ? DROW : ROW; }
    fl_color(color::accent);
    fl_line_style(FL_SOLID, 2);
    fl_rect(X, Y, W, H);
    fl_line_style(0);
  }
  if (!tab->error.empty() || (tab->loaded && !n)) {
    fl_color(color::muted);
    std::string m = tab->error.empty() ? "This folder is empty" : tab->error;
    fl_draw(m.c_str(), x() + 20, y(), w() - 40, h() * 2 / 3, FL_ALIGN_CENTER | FL_ALIGN_WRAP, nullptr, 0);
  }
  if (band_) {
    int X = ox() + min(bx0_, bx1_), Y = max(y() + (opt.details ? HEAD : 0), oy() + min(by0_, by1_));
    fl_color(color::accent);
    fl_rect(X, Y, std::abs(bx1_ - bx0_) + 1, max(1, oy() + max(by0_, by1_) - Y + 1));
  }
  if (!typed_.empty()) {
    int tw = (int)fl_width(typed_.c_str()) + 24, th = 28;
    int X = x() + w() - tw - 12, Y = y() + h() - th - 12 - (bar_->visible() ? BAR : 0);
    fill(color::chrome, X, Y, tw, th);
    fl_color(color::line);
    fl_rect(X, Y, tw, th);
    fl_color(color::text);
    text(typed_, X + 12, baseline(Y, th));
  }
  if (bar_->visible()) draw_child(*bar_);
  fl_pop_clip();
}

void FileView::show_cursor() {
  if (!tab || tab->cursor < 0 || tab->cursor >= (int)tab->view.size()) return;
  int cx, cy, cw;
  cell(tab->cursor, cx, cy, cw);
  int s = tab->scroll;
  if (opt.details) {
    s = min(cy, max(s, cy + DROW + 4 - body_h()));
    tab->scroll = s;
    layout();
    redraw();
    return;
  }
  if (cx + cw + 8 > s + w()) s = cx + cw + 8 - w();
  if (cx - LEFT < s) s = cx - LEFT;
  tab->scroll = s;
  layout();
  redraw();
}

void FileView::select_only(int i) {
  for (Entry &e : tab->all) e.sel = false;
  if (i >= 0) tab->all[tab->view[i]].sel = true;
  tab->cursor = tab->anchor = i;
}

void FileView::select_range(int a, int b) {
  for (Entry &e : tab->all) e.sel = false;
  for (int i = max(0, min(a, b)); i <= max(a, b); i++) tab->all[tab->view[i]].sel = true;
}

void FileView::select_all(bool invert) {
  if (!tab) return;
  for (int i : tab->view) tab->all[i].sel = invert ? !tab->all[i].sel : true;
  on_select();
  redraw();
}

void FileView::move(int to, bool extend) {
  int n = (int)tab->view.size();
  if (!n) return;
  to = max(0, min(n - 1, to));
  if (extend) {
    if (tab->anchor < 0) tab->anchor = max(0, tab->cursor);
    tab->cursor = to;
    select_range(tab->anchor, to);
  } else {
    select_only(to);
  }
  show_cursor();
  on_select();
}

void FileView::typed_timeout(void *d) {
  FileView *v = (FileView *)d;
  v->typed_.clear();
  v->redraw();
}

void FileView::type(const char *s) {
  if (typed_.empty() && (s[0] == '/' || s[0] == '~')) { on_path_typed(s); return; }
  bool fresh = typed_.empty();
  typed_ += s;
  Fl::remove_timeout(typed_timeout, this);
  Fl::add_timeout(1.5, typed_timeout, this);
  auto low = [](const std::string &v) {
    char *ok = g_utf8_make_valid(v.c_str(), -1), *c = g_utf8_casefold(ok, -1);
    std::string r = c;
    g_free(ok); g_free(c);
    return r;
  };
  std::string q = low(typed_);
  int n = (int)tab->view.size(), start = max(0, tab->cursor + (fresh ? 1 : 0));
  for (int k = 0; k < n; k++) {
    int i = (start + k) % n;
    if (low(tab->all[tab->view[i]].name).compare(0, q.size(), q) == 0) { move(i, false); break; }
  }
  redraw();
}

void FileView::apply_band() {
  int l = min(bx0_, bx1_), r = max(bx0_, bx1_), t = min(by0_, by1_), b = max(by0_, by1_);
  for (int i = 0; i < (int)tab->view.size(); i++) {
    int cx, cy, cw;
    cell(i, cx, cy, cw);
    bool in = cx < r && cx + cw > l && cy + 3 < b && cy + (opt.details ? DROW : ROW) - 3 > t;
    tab->all[tab->view[i]].sel = in || before_band_[i];
  }
}

int FileView::handle(int e) {
  if (!tab) return 0;
  if ((e == FL_PUSH || e == FL_MOVE || e == FL_ENTER) && bar_->visible() && Fl::event_inside(bar_))
    return Fl_Group::handle(e);
  bool ctrl = Fl::event_state(FL_CTRL) != 0, shift = Fl::event_state(FL_SHIFT) != 0, alt = Fl::event_state(FL_ALT) != 0;
  switch (e) {
    case FL_FOCUS: on_focus(); redraw(); return 1;
    case FL_UNFOCUS: redraw(); return 1;
    case FL_ENTER:
    case FL_MOVE: {
      int i = at(Fl::event_x(), Fl::event_y());
      if (i != hover_) { hover_ = i; redraw(); }
      Fl_Group::handle(e);
      return 1;
    }
    case FL_LEAVE: hover_ = -1; redraw(); return Fl_Group::handle(e);
    case FL_MOUSEWHEEL:
      if (ctrl) return 0;
      tab->scroll += (Fl::event_dy() + Fl::event_dx()) * (opt.details ? 3 * DROW : 90);
      layout();
      hover_ = at(Fl::event_x(), Fl::event_y());
      redraw();
      return 1;
    case FL_PUSH: {
      take_focus();
      if (opt.details && Fl::event_y() < y() + HEAD) {
        int xs[4], ws[4];
        header(xs, ws);
        if (Fl::event_button() == 1)
          for (int c = 0; c < 4; c++)
            if (Fl::event_x() >= xs[c] && Fl::event_x() < xs[c] + ws[c]) { on_sort(c); break; }
        return 1;
      }
      int b = Fl::event_button(), i = at(Fl::event_x(), Fl::event_y());
      if (b == 3) {
        if (i < 0) select_only(-1);
        else if (!tab->all[tab->view[i]].sel) select_only(i);
        on_select();
        redraw();
        on_menu();
        return 1;
      }
      if (b == 2) { if (i >= 0) on_open(tab->view[i], true); return 1; }
      push_ = -1;
      reselect_ = false;
      if (b != 1) return 0;  // back / forward buttons belong to the window
      if (i < 0) {
        if (!ctrl && !shift) select_only(-1);
        before_band_.clear();
        for (int k : tab->view) before_band_.push_back(tab->all[k].sel);
        bx0_ = bx1_ = Fl::event_x() - ox();
        by0_ = by1_ = Fl::event_y() - oy();
        band_ = true;
      } else if (Fl::event_clicks() && !ctrl && !shift && i == tab->cursor) {
        Fl::event_clicks(0);
        on_open(tab->view[i], false);
        return 1;
      } else if (ctrl) {
        Entry &en = tab->all[tab->view[i]];
        en.sel = !en.sel;
        tab->cursor = tab->anchor = i;
      } else if (shift) {
        if (tab->anchor < 0) tab->anchor = i;
        tab->cursor = i;
        select_range(tab->anchor, i);
      } else if (tab->all[tab->view[i]].sel) {
        tab->cursor = i;
        reselect_ = true;
      } else {
        select_only(i);
      }
      if (i >= 0 && tab->all[tab->view[i]].sel) { push_ = i; push_x_ = Fl::event_x(); push_y_ = Fl::event_y(); }
      on_select();
      redraw();
      return 1;
    }
    case FL_DRAG:
      if (push_ >= 0 && std::abs(Fl::event_x() - push_x_) + std::abs(Fl::event_y() - push_y_) > 10) {
        push_ = -1;
        reselect_ = false;
        on_drag();
        return 1;
      }
      if (band_) {
        int at = opt.details ? Fl::event_y() - y() - HEAD : Fl::event_x() - x();
        int len = opt.details ? body_h() : w();
        if (at > len - 10) tab->scroll += 20;
        if (at < 10) tab->scroll -= 20;
        layout();
        int bottom = opt.details ? max(body_h(), (int)tab->view.size() * DROW + 4) : h();
        bx1_ = max(0, min(max(content_w_, w()) - 1, Fl::event_x() - ox()));
        by1_ = max(0, min(bottom - 1, Fl::event_y() - oy()));
        apply_band();
        on_select();
        redraw();
      }
      return 1;
    case FL_RELEASE:
      if (band_) { band_ = false; redraw(); }
      if (reselect_ && push_ >= 0 && push_ < (int)tab->view.size()) { select_only(push_); on_select(); redraw(); }
      push_ = -1;
      reselect_ = false;
      return 1;
    case FL_DND_ENTER:
    case FL_DND_DRAG: {
      int i = at(Fl::event_x(), Fl::event_y());
      if (i >= 0 && !tab->all[tab->view[i]].dir) i = -1;
      if (i != drop_) { drop_ = i; redraw(); }
      return 1;
    }
    case FL_DND_LEAVE: drop_ = -2; redraw(); return 1;
    case FL_DND_RELEASE: return 1;
    case FL_PASTE: {
      if (drop_ < -1) return 0;
      int i = drop_ >= 0 && drop_ < (int)tab->view.size() ? tab->view[drop_] : -1;
      drop_ = -2;
      redraw();
      on_drop(std::string(Fl::event_text(), Fl::event_length()), i);
      return 1;
    }
    case FL_KEYBOARD: {
      int k = Fl::event_key(), c = tab->cursor, n = (int)tab->view.size();
      if (!alt && !ctrl) {
        switch (k) {
          case FL_Up: move(c < 0 ? 0 : c - 1, shift); return 1;
          case FL_Down: move(c + 1, shift); return 1;
          case FL_Left: if (opt.details) return 1; move(c < 0 ? 0 : c - rows_ < 0 ? c : c - rows_, shift); return 1;
          case FL_Right: if (opt.details) return 1; move(c < 0 ? 0 : c + rows_, shift); return 1;
          case FL_Home: move(0, shift); return 1;
          case FL_End: move(n - 1, shift); return 1;
          case FL_Page_Up:
          case FL_Page_Down: {
            int cols = max(1, (int)col_x_.size() - 1);
            int page = max(1, w() * cols / max(1, content_w_)) * rows_;
            if (opt.details) page = max(1, body_h() / DROW - 1);
            move(max(0, c) + (k == FL_Page_Up ? -page : page), shift);
            return 1;
          }
          case FL_Escape:
            if (!typed_.empty()) { typed_timeout(this); return 1; }
            select_only(-1); on_select(); redraw();
            return 1;
          case FL_Enter:
          case FL_KP_Enter: {
            auto s = tab->selected();
            if (s.size() == 1) on_open(s[0], shift);
            else if (s.empty() && c >= 0 && c < n) on_open(tab->view[c], shift);
            return 1;
          }
          case FL_Tab: return 0;
        }
        const char *t = Fl::event_text();
        if (t && (unsigned char)t[0] >= ' ' && t[0] != 127 && !(t[0] == ' ' && typed_.empty())) { type(t); return 1; }
      }
      if (k == ' ' && c >= 0 && c < n) {
        Entry &en = tab->all[tab->view[c]];
        en.sel = !en.sel;
        on_select();
        redraw();
        return 1;
      }
      return 0;
    }
  }
  return Fl_Group::handle(e);
}

// ---------------------------------------------------------------- Sidebar

Sidebar::Sidebar() : Fl_Widget(0, 0, 157, 10) {}

int Sidebar::total() const {
  int t = 4;
  for (int i = 0; i < (int)places.size(); i++) t += row_h(i);
  return t;
}

int Sidebar::at(int my) const {
  int ry = y() + 1 - scroll_;
  for (int i = 0; i < (int)places.size(); ry += row_h(i++))
    if (my >= ry && my < ry + row_h(i)) return places[i].header ? -1 : i;
  return -1;
}

void Sidebar::draw() {
  scroll_ = max(0, min(scroll_, total() - h()));
  fl_push_clip(x(), y(), w(), h());
  fill(color::bg, x(), y(), w(), h());
  int ry = y() + 1 - scroll_;
  for (int i = 0; i < (int)places.size(); ry += row_h(i++)) {
    const Place &p = places[i];
    if (p.header) {
      fl_font(FL_HELVETICA_BOLD, fs);
      fl_color(color::text);
      text(p.label, x() + 8, baseline(ry, row_h(i)));
      continue;
    }
    bool on = (!p.path.empty() && p.path == current) || i == drop_;
    if (on || i == hover_) fill(on ? color::band : color::hover, x(), ry, w(), row_h(i));
    if (Fl_Image *im = icon({p.icon, "drive-harddisk", "folder"}, 32, p.path.empty())) im->draw(x() + 16, ry + 1);
    if (p.bad) if (Fl_Image *im = icon({"emblem-unreadable"}, 16)) im->draw(x() + 32, ry + 17);
    fl_font(FL_HELVETICA, fs);
    fl_color(color::text);
    text(ellipsize(p.label, w() - 58), x() + 52, baseline(ry, row_h(i)));
  }
  fl_pop_clip();
}

int Sidebar::handle(int e) {
  switch (e) {
    case FL_ENTER:
    case FL_MOVE: {
      int i = at(Fl::event_y());
      if (i != hover_) {
        hover_ = i;
        copy_tooltip(i >= 0 ? (places[i].path.empty() ? "Click to mount" : places[i].path.c_str()) : nullptr);
        redraw();
      }
      return 1;
    }
    case FL_LEAVE: hover_ = -1; redraw(); return 1;
    case FL_MOUSEWHEEL: scroll_ += Fl::event_dy() * 40; redraw(); return 1;
    case FL_DND_ENTER:
    case FL_DND_DRAG: {
      int i = at(Fl::event_y());
      if (i >= 0 && (places[i].path.empty() || places[i].bad)) i = -1;
      if (i != drop_) { drop_ = i; redraw(); }
      return 1;
    }
    case FL_DND_LEAVE: drop_ = -1; redraw(); return 1;
    case FL_DND_RELEASE: return drop_ >= 0;
    case FL_PASTE: {
      if (drop_ < 0 || drop_ >= (int)places.size()) return 0;
      Place p = places[drop_];
      drop_ = -1;
      redraw();
      on_drop(p, std::string(Fl::event_text(), Fl::event_length()));
      return 1;
    }
    case FL_PUSH: return Fl::event_button() <= 3;
    case FL_RELEASE: {
      int i = at(Fl::event_y());
      if (i < 0 || !Fl::event_inside(this)) return 1;
      Place p = places[i];  // a copy: the callback may replace the list
      if (Fl::event_button() == 3) on_menu(p);
      else on_go(p, Fl::event_button() == 2);
      return 1;
    }
  }
  return Fl_Widget::handle(e);
}

// ---------------------------------------------------------------- StatusBar

void StatusBar::draw() {
  fl_push_clip(x(), y(), w(), h());
  fill(color::chrome, x(), y(), w(), h());
  fill(color::line, x(), y(), w(), 1);
  fl_font(FL_HELVETICA, fs);
  fl_color(color::text);
  ::text(ellipsize(this->text, w() - 28), x() + 14, baseline(y(), h()));
  fl_pop_clip();
}
