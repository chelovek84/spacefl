// main.cpp - the window: menus, toolbar, sidebar, one or two panes.
#include "dialogs.h"
#include "icons.h"
#include "widgets.h"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Menu_Button.H>
#include <FL/Fl_Preferences.H>
#include <FL/fl_draw.H>
#include <sys/inotify.h>
#include <unistd.h>

#include <algorithm>
#include <clocale>
#include <cstring>
#include <deque>
#include <future>
#include <thread>

static const int MENU_H = 24, TOOL_H = 43, TABS_H = 37, STATUS_H = 24;

// Runs fn after the current event, so a menu can be rebuilt by its own item.
static void later(std::function<void()> fn, double t = 0) {
  Fl::add_timeout(t, [](void *p) { auto *f = (std::function<void()> *)p; (*f)(); delete f; },
                  new std::function<void()>(std::move(fn)));
}

static void copy_text(const std::string &s) {
  Fl::copy(s.c_str(), (int)s.size(), 1);
  Fl::copy(s.c_str(), (int)s.size(), 0);
}

// ---------------------------------------------------------------- menus

// Fills an Fl_Menu_ with std::function callbacks.
struct Menu {
  Fl_Menu_ *m;
  std::deque<std::function<void()>> fns;
  void add(const std::string &label, int key, std::function<void()> fn, int flags = 0) {
    fns.push_back(std::move(fn));
    m->add(label.c_str(), key, [](Fl_Widget *, void *p) { later(*(std::function<void()> *)p); }, &fns.back(), flags);
  }
  static std::string esc(const std::string &s) {
    std::string r;
    for (char c : s) { if (c == '/' || c == '\\' || (c == '_' && r.empty())) r += '\\'; if (c == '&') r += '&'; r += c; }
    return r;
  }
};

static Fl_Boxtype MENU_BOX = FL_FREE_BOXTYPE;
static void menu_style(Fl_Menu_ *m) {
  m->textsize(fs);
  m->textcolor(color::text);
  m->color(color::chrome);
  m->selection_color(color::sel);
  m->down_box(FL_FLAT_BOX);
  m->menu_box(MENU_BOX);
}

// ---------------------------------------------------------------- Pane

class Pane : public Fl_Group {
 public:
  std::vector<TabPtr> tabs;
  TabBar *bar;
  FileView *view;
  StatusBar *status;
  int watch = -1;  // inotify watch on the shown folder

  Pane();
  TabPtr tab() const { return bar->current < (int)tabs.size() ? tabs[bar->current] : nullptr; }
  void go(const std::string &path, bool remember = true, const std::string &select = "");
  void add_tab(const std::string &path, bool show = true);
  void close_tab(int i);
  void show_tab(int i);
  void reload();
  void history(bool fwd);
  void up();
  void open(int entry, bool new_tab);
  std::vector<std::string> targets() const;  // selected paths
  void update_status();
  void resize(int X, int Y, int W, int H) override {
    Fl_Widget::resize(X, Y, W, H);
    bar->resize(X, Y, W, TABS_H);
    view->resize(X, Y + TABS_H, W, std::max(1, H - TABS_H - STATUS_H));
    status->resize(X, Y + H - STATUS_H, W, STATUS_H);
  }
};

class MainWin : public Fl_Double_Window {
 public:
  Fl_Menu_Bar *menubar;
  Menu menu;
  ToolButton *b_new, *b_back, *b_fwd, *b_up, *b_home, *b_reload;
  Location *location;
  Sidebar *side;
  Fl_Box *line1, *line2, *split_line;
  Pane *panes[2];
  int active = 0;
  bool split = false, side_on = true;
  int side_w = 157;
  double ratio = 0.5;
  JobStrip *strip;
  std::vector<ops::Undo> undos;  // newest last
  bool dragging = false;         // a drag that started in this window
  bool keep_session = true;  // false when started with folders to open

  MainWin(int w, int h);
  Pane *pane() { return panes[active]; }
  void layout();
  void sync();            // everything that shows the current folder
  void build_menu();
  void restyle();
  void set_active(Pane *p);
  void toggle_split();
  void options_changed();
  void refresh_places();
  void context_menu();
  void tab_menu(int i);
  void place_menu(const Place &p);
  void go_place(const Place &p, bool new_tab);
  void focus_path(const std::string &start = "");
  void copy_names(bool full);
  void restore(int argc, char **argv);
  void save();
  void save_soon();
  // File operations
  void start(std::shared_ptr<ops::Job> job, const std::string &title, const std::string &undo_label);
  void finished(std::shared_ptr<Running> r, const std::string &undo_label);
  void tick();
  void transfer(ops::Kind k, const std::vector<std::string> &items, const std::string &dest);
  void clip(bool cut);
  void paste(const std::string &dest);
  void trash();
  void erase();
  void rename();
  void new_folder();
  void undo();
  void remember(ops::Undo u);
  void drag();
  void drop(const std::string &dest, const std::string &text);
  void quit();
  void hide() override { if (shown()) save(); Fl_Double_Window::hide(); }
  void resize(int X, int Y, int W, int H) override { Fl_Double_Window::resize(X, Y, W, H); layout(); }
  int handle(int e) override;

 private:
  int grab_ = 0;  // 1 sidebar edge, 2 split line
  int edge_at(int mx, int my) const;
  void sort_items(Menu &m, const std::string &prefix);
};
static MainWin *win;
static int inotify_fd = -1;

Pane::Pane() : Fl_Group(0, 0, 100, 100) {
  bar = new TabBar;
  bar->tabs = &tabs;
  view = new FileView;
  status = new StatusBar;
  end();
  resizable(nullptr);
  bar->on_select = [this](int i) { win->set_active(this); show_tab(i); view->take_focus(); };
  bar->on_close = [this](int i) { close_tab(i); };
  bar->on_new = [this] { win->set_active(this); add_tab(tab()->path); };
  bar->on_moved = [] { win->save_soon(); };
  bar->on_menu = [](int i) { win->tab_menu(i); };
  view->on_open = [this](int e, bool nt) { open(e, nt); };
  view->on_menu = [] { win->context_menu(); };
  view->on_select = [this] { update_status(); };
  view->on_focus = [this] { win->set_active(this); };
  view->on_drag = [] { win->drag(); };
  view->on_drop = [this](std::string text, int e) {
    win->drop(e < 0 ? tab()->path : join(tab()->path, tab()->all[e].name), text);
  };
  view->on_sort = [](int c) {
    if (opt.sort == c) opt.desc = !opt.desc;
    else { opt.sort = c; opt.desc = false; }
    win->options_changed();
  };
  view->on_path_typed = [](std::string s) { win->focus_path(s); };
}

void Pane::show_tab(int i) {
  if (tabs.empty()) return;
  bar->current = std::max(0, std::min(i, (int)tabs.size() - 1));
  view->set_tab(tab());
  bar->reveal();
  if (watch >= 0) {
    // The other pane may watch the same folder and share the descriptor.
    Pane *other = win->panes[win->panes[0] == this];
    if (other->watch != watch) inotify_rm_watch(inotify_fd, watch);
  }
  watch = inotify_add_watch(inotify_fd, tab()->path.c_str(),
      IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE | IN_ATTRIB | IN_DELETE_SELF | IN_ONLYDIR);
  update_status();
  win->sync();
  reload();
}

void Pane::reload() {
  TabPtr t = tab();
  if (!t) return;
  load(t, [this, t] {
    if (tab() != t) return;
    bool jump = !t->select_after.empty();
    t->select_after.clear();
    view->changed();
    if (jump) view->show_cursor();
    update_status();
  });
}

void Pane::go(const std::string &path, bool remember, const std::string &select) {
  TabPtr t = tab();
  if (path == t->path && select.empty()) { reload(); return; }
  if (remember && path != t->path) { t->back.push_back(t->path); t->fwd.clear(); }
  if (path != t->path) {
    t->path = path;
    t->all.clear(); t->view.clear();
    t->cursor = t->anchor = -1;
    t->scroll = 0;
    t->loaded = false;
    t->error.clear();
    t->free_space = -1;
  }
  t->select_after.clear();
  if (!select.empty()) t->select_after = {select};
  show_tab(bar->current);
}

void Pane::add_tab(const std::string &path, bool show) {
  auto t = std::make_shared<Tab>();
  t->path = path;
  int at = tabs.empty() ? 0 : bar->current + 1;
  if (!show) at = (int)tabs.size();
  tabs.insert(tabs.begin() + at, t);
  if (show) show_tab(at);
}

void Pane::close_tab(int i) {
  if (i < 0 || i >= (int)tabs.size()) return;
  if (tabs.size() == 1) {
    if (win->split) win->toggle_split();
    else win->quit();
    return;
  }
  tabs.erase(tabs.begin() + i);
  show_tab(i < bar->current ? bar->current - 1 : bar->current);
}

void Pane::history(bool fwd) {
  TabPtr t = tab();
  auto &from = fwd ? t->fwd : t->back, &to = fwd ? t->back : t->fwd;
  if (from.empty()) return;
  std::string old = t->path, p = from.back();
  from.pop_back();
  to.push_back(old);
  go(p, false, parent_of(old) == p ? base_of(old) : "");
}

void Pane::up() {
  std::string p = tab()->path;
  if (p != "/") go(parent_of(p), true, base_of(p));
}

void Pane::open(int entry, bool new_tab) {
  const Entry &e = tab()->all[entry];
  std::string p = join(tab()->path, e.name);
  if (e.dir) { if (new_tab) add_tab(p); else go(p); return; }
  if (new_tab) return;
  std::string err = open_file(p);
  if (!err.empty()) tell("Can't open \"" + e.name + "\"", err);
}

std::vector<std::string> Pane::targets() const {
  std::vector<std::string> r;
  if (TabPtr t = tab()) for (int i : t->selected()) r.push_back(join(t->path, t->all[i].name));
  return r;
}

void Pane::update_status() {
  TabPtr t = tab();
  std::string s;
  if (!t) return;
  if (!t->loaded) s = "Loading\xE2\x80\xA6";
  else {
    auto sel = t->selected();
    auto count = [](int n, const char *what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); };
    if (sel.size() == 1) {
      const Entry &e = t->all[sel[0]];
      s = "\"" + e.name + "\"";
      if (!e.dir) s += "  |  " + human(e.size, true);
      time_t when = e.mtime;
      char buf[32];
      strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", localtime(&when));
      s += std::string("  |  ") + buf;
    } else {
      int dirs = 0, files = 0;
      int64_t bytes = 0;
      for (int i : sel.empty() ? t->view : sel) {
        if (t->all[i].dir) dirs++;
        else { files++; bytes += t->all[i].size; }
      }
      if (dirs) s = count(dirs, "folder");
      if (files) s += (dirs ? "  |  " : "") + count(files, "file") + ": " + human(bytes, true);
      if (!dirs && !files) s = "0 items";
      if (!sel.empty()) s = "Selection: " + s;
      if (sel.empty() && t->free_space >= 0) s += "  |  Free space: " + human(t->free_space);
    }
  }
  status->text = s;
  status->redraw();
}

// ---------------------------------------------------------------- MainWin

MainWin::MainWin(int W, int H) : Fl_Double_Window(W, H) {
  color(color::chrome);
  menubar = new Fl_Menu_Bar(0, 0, W, MENU_H);
  menubar->box(FL_FLAT_BOX);
  menu_style(menubar);
  menu.m = menubar;
  b_new = new ToolButton("tab-new", "New tab (Ctrl+T)", [this] { pane()->add_tab(pane()->tab()->path); });
  b_back = new ToolButton("go-previous", "Back (Alt+Left)", [this] { pane()->history(false); });
  b_fwd = new ToolButton("go-next", "Forward (Alt+Right)", [this] { pane()->history(true); });
  b_up = new ToolButton("go-up", "Up (Alt+Up)", [this] { pane()->up(); });
  b_home = new ToolButton("go-home", "Home (Alt+Home)", [this] { pane()->go(home()); });
  location = new Location;
  b_reload = new ToolButton("view-refresh", "Reload (F5)", [this] { pane()->reload(); });
  side = new Sidebar;
  auto line = [] { auto *b = new Fl_Box(FL_FLAT_BOX, 0, 0, 1, 1, nullptr); b->color(color::line); return b; };
  line1 = line();
  line2 = line();
  for (auto &p : panes) p = new Pane;
  split_line = line();
  strip = new JobStrip;
  end();
  resizable(nullptr);
  size_range(420, 260, 0, 0);

  location->on_leave = [this] { pane()->view->take_focus(); };
  location->on_go = [this](std::string p) {
    if (is_dir(p)) { pane()->view->take_focus(); pane()->go(p); }
    else if (!access(p.c_str(), F_OK)) { pane()->view->take_focus(); pane()->go(parent_of(p), true, base_of(p)); }
    else tell("Folder not found", "There is no folder \"" + p + "\".");
  };
  side->on_go = [this](const Place &p, bool nt) { go_place(p, nt); };
  side->on_drop = [this](const Place &p, std::string text) { drop(p.path, text); };
  side->on_menu = [this](const Place &p) { place_menu(p); };
}

void MainWin::layout() {
  int W = w(), sh = strip->wanted_h(), H = h() - sh, y = MENU_H;
  menubar->resize(0, 0, W, MENU_H);
  int x = 5, by = y + 4;
  for (ToolButton *b : {b_new, b_back, b_fwd, b_up, b_home}) { b->resize(x, by, 34, 34); x += 37; }
  location->resize(194, by, W - 194 - 45, 34);
  b_reload->resize(W - 39, by, 34, 34);
  y += TOOL_H;
  line1->resize(0, y - 1, W, 1);
  int sw = side_on ? std::max(90, std::min(side_w, W / 2)) : 0;
  if (side_on) { side->show(); line2->show(); } else { side->hide(); line2->hide(); }
  side->resize(0, y, std::max(1, sw), H - y);
  line2->resize(sw, y, 1, H - y);
  int px = side_on ? sw + 1 : 0, pw = W - px;
  if (split) {
    int a = std::max(120, std::min(pw - 121, (int)(pw * ratio)));
    panes[0]->resize(px, y, a, H - y);
    split_line->resize(px + a, y, 1, H - y);
    panes[1]->resize(px + a + 1, y, pw - a - 1, H - y);
    split_line->show(); panes[1]->show();
  } else {
    split_line->hide();
    panes[!active]->hide();
    panes[active]->resize(px, y, pw, H - y);
    panes[active]->show();
  }
  strip->resize(0, H, W, std::max(1, sh));
  if (sh) strip->show(); else strip->hide();
  init_sizes();
  redraw();
}

int MainWin::edge_at(int mx, int my) const {
  if (my < MENU_H + TOOL_H) return 0;
  if (side_on && std::abs(mx - line2->x()) <= 3) return 1;
  if (split && std::abs(mx - split_line->x()) <= 3) return 2;
  return 0;
}

int MainWin::handle(int e) {
  switch (e) {
    case FL_MOVE: {
      static bool shown = false;
      bool on = edge_at(Fl::event_x(), Fl::event_y());
      if (on != shown) { shown = on; cursor(on ? FL_CURSOR_WE : FL_CURSOR_DEFAULT); }
      break;
    }
    case FL_PUSH:
      if (Fl::event_button() == 4) { pane()->history(false); return 1; }
      if (Fl::event_button() == 5) { pane()->history(true); return 1; }
      grab_ = Fl::event_button() == 1 ? edge_at(Fl::event_x(), Fl::event_y()) : 0;
      if (grab_) return 1;
      break;
    case FL_DRAG:
      if (grab_ == 1) side_w = std::max(90, std::min(w() / 2, Fl::event_x()));
      if (grab_ == 2) {
        int px = panes[0]->x();
        ratio = std::max(0.1, std::min(0.9, double(Fl::event_x() - px) / (w() - px)));
      }
      if (grab_) { layout(); return 1; }
      break;
    case FL_RELEASE:
      if (grab_) { grab_ = 0; save_soon(); return 1; }
      break;
    case FL_KEYBOARD:
    case FL_SHORTCUT:
      if (Fl::event_key() == FL_Escape) return 1;  // FLTK would close the window
      if (Fl::focus() != location && Fl::event_key() == FL_BackSpace && !Fl::event_state(FL_CTRL | FL_ALT | FL_SHIFT)) {
        pane()->history(false);
        return 1;
      }
      break;
  }
  return Fl_Double_Window::handle(e);
}

void MainWin::set_active(Pane *p) {
  int i = p == panes[1];
  if (i == active) return;
  active = i;
  sync();
}

void MainWin::sync() {
  TabPtr t = pane()->tab();
  if (!t) return;
  for (int i = 0; i < 2; i++) { panes[i]->bar->focused = i == active; panes[i]->bar->redraw(); }
  copy_label(t->path.c_str());
  location->set_path(t->path);
  auto set = [](Fl_Widget *w, bool on) { if (on) w->activate(); else w->deactivate(); };
  set(b_back, !t->back.empty());
  set(b_fwd, !t->fwd.empty());
  set(b_up, t->path != "/");
  side->current = t->path;
  side->redraw();
  save_soon();
}

void MainWin::toggle_split() {
  split = !split;
  if (split) {
    Pane *other = panes[!active];
    // The pane that is showing always becomes the left one.
    if (active == 1) { std::swap(panes[0], panes[1]); active = 0; other = panes[1]; }
    if (other->tabs.empty()) other->add_tab(pane()->tab()->path);
    layout();
    other->show_tab(other->bar->current);
  } else {
    layout();
  }
  sync();
  pane()->view->take_focus();
  build_menu();
}

void MainWin::options_changed() {
  for (Pane *p : panes) {
    for (auto &t : p->tabs) t->arrange();
    if (p->tab()) { p->view->changed(); p->view->show_cursor(); p->update_status(); }
  }
  build_menu();
  save_soon();
}

void MainWin::focus_path(const std::string &start) {
  location->take_focus();
  if (start.empty()) location->insert_position(location->size(), 0);
  else { location->value(start.c_str()); location->insert_position(location->size()); }
}

void MainWin::copy_names(bool full) {
  std::string s;
  auto sel = pane()->targets();
  if (sel.empty()) sel.push_back(pane()->tab()->path);
  for (auto &p : sel) s += (s.empty() ? "" : "\n") + (full ? p : base_of(p));
  copy_text(s);
}

void MainWin::sort_items(Menu &m, const std::string &prefix) {
  const char *names[] = {"Name", "Size", "Type", "Date modified"};
  for (int i = 0; i < 4; i++)
    m.add(prefix + names[i], 0, [this, i] { opt.sort = i; options_changed(); },
          FL_MENU_RADIO | (opt.sort == i ? FL_MENU_VALUE : 0) | (i == 3 ? FL_MENU_DIVIDER : 0));
  m.add(prefix + "Reversed", 0, [this] { opt.desc = !opt.desc; options_changed(); },
        FL_MENU_TOGGLE | (opt.desc ? FL_MENU_VALUE : 0));
}

void MainWin::restyle() {
  set_dark(opt.dark);
  fade_to = color::bg;
  color(color::chrome);
  menu_style(menubar);
  location->restyle();
  for (Fl_Widget *l : {line1, line2, split_line}) l->color(color::line);
  for (Pane *p : panes) p->view->restyle();
  redraw();
}

void MainWin::build_menu() {
  Menu &m = menu;
  menubar->clear();
  m.fns.clear();
  const int C = FL_CTRL, S = FL_SHIFT, A = FL_ALT, DIV = FL_MENU_DIVIDER;
  auto check = [](bool on) { return FL_MENU_TOGGLE | (on ? FL_MENU_VALUE : 0); };
  m.add("File/New tab", C | 't', [this] { pane()->add_tab(pane()->tab()->path); });
  m.add("File/New window", C | 'n', [this] {
    new_window(pane()->tab()->path);
  }, DIV);
  m.add("File/New folder\xE2\x80\xA6", C | S | 'n', [this] { new_folder(); }, DIV);
  m.add("File/Open terminal here", FL_F + 4, [this] { open_terminal(pane()->tab()->path); }, DIV);
  m.add("File/Close tab", C | 'w', [this] { pane()->close_tab(pane()->bar->current); });
  m.add("File/Quit", C | 'q', [this] { quit(); });
  m.add("Edit/Undo" + (undos.empty() ? "" : " " + undos.back().label), C | 'z', [this] { undo(); },
        DIV | (undos.empty() ? FL_MENU_INACTIVE : 0));
  m.add("Edit/Cut", C | 'x', [this] { clip(true); });
  m.add("Edit/Copy", C | 'c', [this] { clip(false); });
  m.add("Edit/Paste", C | 'v', [this] { paste(pane()->tab()->path); }, DIV);
  m.add("Edit/Rename\xE2\x80\xA6", FL_F + 2, [this] { rename(); });
  m.add("Edit/Move to Trash", FL_Delete, [this] { trash(); });
  m.add("Edit/Delete permanently\xE2\x80\xA6", S | FL_Delete, [this] { erase(); }, DIV);
  m.add("Edit/Select all", C | 'a', [this] { pane()->view->select_all(); });
  m.add("Edit/Invert selection", 0, [this] { pane()->view->select_all(true); }, DIV);
  m.add("Edit/Copy name", 0, [this] { copy_names(false); });
  m.add("Edit/Copy path", C | S | 'c', [this] { copy_names(true); });
  m.add("View/Reload", FL_F + 5, [this] { pane()->reload(); }, DIV);
  m.add("View/Split view", FL_F + 3, [this] { toggle_split(); }, check(split));
  m.add("View/Sidebar", FL_F + 9, [this] { side_on = !side_on; layout(); build_menu(); save_soon(); }, check(side_on));
  m.add("View/Hidden files", C | 'h', [this] { opt.hidden = !opt.hidden; options_changed(); }, check(opt.hidden) | DIV);
  m.add("View/Details", C | 'd', [this] {
    opt.details = !opt.details;
    for (Pane *p : panes) for (auto &t : p->tabs) t->scroll = 0;
    options_changed();
  }, check(opt.details));
  sort_items(m, "View/Sort by/");
  m.add("View/Dark theme", 0, [this] { opt.dark = !opt.dark; restyle(); build_menu(); save_soon(); }, check(opt.dark));
  m.add("Go/Back", A | FL_Left, [this] { pane()->history(false); });
  m.add("Go/Forward", A | FL_Right, [this] { pane()->history(true); });
  m.add("Go/Up", A | FL_Up, [this] { pane()->up(); });
  m.add("Go/Home", A | FL_Home, [this] { pane()->go(home()); }, DIV);
  m.add("Go/Type a path\xE2\x80\xA6", C | 'l', [this] { focus_path(); });
  for (const Place &p : side->places)
    if (!p.header && !p.path.empty()) {
      // The number keeps two bookmarks with the same name apart.
      std::string label = "Bookmarks/" + Menu::esc(p.label);
      if (menubar->find_index(label.c_str()) >= 0) label += "  (" + Menu::esc(p.path) + ")";
      Place copy = p;
      m.add(label, 0, [this, copy] { go_place(copy, false); });
    }
  m.add("Help/About SpaceFL", 0, [] {
    tell("SpaceFL " SPACEFL_VERSION, "A calm file manager built with FLTK " + std::to_string(FL_MAJOR_VERSION) + "." +
                    std::to_string(FL_MINOR_VERSION) + "." + std::to_string(FL_PATCH_VERSION) + " and GIO.");
  });
  menubar->redraw();
}

static void popup(Menu &m) {
  menu_style(m.m);
  m.m->type(Fl_Menu_Button::POPUP3);  // at the mouse pointer
  ((Fl_Menu_Button *)m.m)->popup();
  // Items run a moment later, from a copy: the menu can go now.
}

static void app_items(Menu &m, const std::string &type, const std::vector<std::string> &paths) {
  int n = 0;
  for (auto &a : apps_for(type)) {
    std::string id = a.id;
    m.add("Open with/" + Menu::esc(a.name), 0, [id, paths] {
      std::string err = open_with(id, paths);
      if (!err.empty()) tell("That didn't work", err);
    });
    n++;
  }
  if (!n) m.add("Open with/No applications found", 0, [] {}, FL_MENU_INACTIVE);
}

void MainWin::context_menu() {
  Fl_Group::current(nullptr);
  Fl_Menu_Button mb(0, 0, 0, 0);
  Menu m{&mb, {}};
  TabPtr t = pane()->tab();
  auto sel = t->selected();
  if (sel.empty()) {
    m.add("New folder\xE2\x80\xA6", FL_CTRL | FL_SHIFT | 'n', [this] { new_folder(); });
    m.add("Paste", FL_CTRL | 'v', [this] { paste(pane()->tab()->path); },
          FL_MENU_DIVIDER | (get_clip().paths.empty() ? FL_MENU_INACTIVE : 0));
    sort_items(m, "Sort by/");
    m.add("Hidden files", FL_CTRL | 'h', [this] { opt.hidden = !opt.hidden; options_changed(); },
          FL_MENU_TOGGLE | (opt.hidden ? FL_MENU_VALUE : 0) | FL_MENU_DIVIDER);
    m.add("Copy path", 0, [this] { copy_names(true); });
    m.add("Open terminal here", FL_F + 4, [this] { open_terminal(pane()->tab()->path); });
    popup(m);
    return;
  }
  auto paths = pane()->targets();
  const Entry e = t->all[sel[0]];
  if (sel.size() == 1) {
    std::string p = paths[0];
    if (e.dir) {
      m.add("Open", 0, [this, p] { pane()->go(p); });
      m.add("Open in new tab", 0, [this, p] { pane()->add_tab(p); });
    } else {
      m.add("Open", 0, [p] { std::string err = open_file(p); if (!err.empty()) tell("That didn't work", err); });
    }
  }
  bool same = true;
  for (int i : sel) same = same && t->all[i].type == e.type;
  if (same) app_items(m, e.type, paths);
  m.add("Cut", FL_CTRL | 'x', [this] { clip(true); });
  bool into = sel.size() == 1 && e.dir && !get_clip().paths.empty();
  m.add("Copy", FL_CTRL | 'c', [this] { clip(false); }, into ? 0 : FL_MENU_DIVIDER);
  if (into) { std::string p = paths[0]; m.add("Paste into folder", 0, [this, p] { paste(p); }, FL_MENU_DIVIDER); }
  m.add("Rename\xE2\x80\xA6", FL_F + 2, [this] { rename(); }, sel.size() == 1 ? 0 : FL_MENU_INACTIVE);
  m.add("Move to Trash", FL_Delete, [this] { trash(); });
  m.add("Delete permanently\xE2\x80\xA6", FL_SHIFT | FL_Delete, [this] { erase(); }, FL_MENU_DIVIDER);
  m.add("Copy name", 0, [this] { copy_names(false); });
  m.add("Copy path", FL_CTRL | FL_SHIFT | 'c', [this] { copy_names(true); });
  std::string dir = sel.size() == 1 && e.dir ? paths[0] : t->path;
  m.add("Open terminal here", FL_F + 4, [dir] { open_terminal(dir); });
  popup(m);
}

void MainWin::tab_menu(int i) {
  Fl_Group::current(nullptr);
  Fl_Menu_Button mb(0, 0, 0, 0);
  Menu m{&mb, {}};
  Pane *p = pane();
  std::string path = p->tabs[i]->path;
  m.add("Duplicate tab", 0, [p, path] { p->add_tab(path); });
  m.add("Copy path", 0, [path] { copy_text(path); }, FL_MENU_DIVIDER);
  m.add("Close tab", FL_CTRL | 'w', [p, i] { p->close_tab(i); });
  m.add("Close other tabs", 0, [p, i] {
    TabPtr t = p->tabs[i];
    p->tabs = {t};
    p->show_tab(0);
  }, p->tabs.size() < 2 ? FL_MENU_INACTIVE : 0);
  popup(m);
}

void MainWin::go_place(const Place &p, bool new_tab) {
  if (p.path.empty()) {
    mount_volume(p.volume, [this, new_tab](std::string path, std::string err) {
      if (!err.empty()) tell("That didn't work", err);
      else if (!path.empty()) { if (new_tab) pane()->add_tab(path); else pane()->go(path); }
    });
    return;
  }
  if (new_tab) pane()->add_tab(p.path); else pane()->go(p.path);
  pane()->view->take_focus();
}

void MainWin::place_menu(const Place &p) {
  Fl_Group::current(nullptr);
  Fl_Menu_Button mb(0, 0, 0, 0);
  Menu m{&mb, {}};
  m.add(p.path.empty() ? "Mount and open" : "Open", 0, [this, p] { go_place(p, false); });
  m.add("Open in new tab", 0, [this, p] { go_place(p, true); });
  if (p.mount)
    m.add("Unmount", 0, [p] { unmount(p.mount, [](std::string err) { if (!err.empty()) tell("That didn't work", err); }); });
  popup(m);
}

void MainWin::refresh_places() {
  side->places = read_places();
  side->redraw();
  build_menu();
}

// ---------------------------------------------------------------- file operations

static std::string things(const std::vector<std::string> &v) {
  return v.size() == 1 ? "\"" + base_of(v[0]) + "\"" : std::to_string(v.size()) + " items";
}

// Asks on the window's thread while the worker waits for the answer.
template <class T> static T on_window(std::function<T()> fn) {
  std::promise<T> answer;
  on_ui([&] { answer.set_value(fn()); });
  return answer.get_future().get();
}

static ops::Clash ask_clash(const ops::ClashInfo &c, bool &all) {
  auto line = [](int64_t size, int64_t when) {
    char buf[32];
    time_t t = when;
    strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", localtime(&t));
    return human(size) + ",  " + buf;
  };
  std::string name = "\"" + base_of(c.dst) + "\"", where = "\"" + base_of(parent_of(c.dst)) + "\"";
  using C = ops::Clash;
  if (c.merge) {
    const C r[] = {C::REPLACE, C::KEEP_BOTH, C::SKIP, C::CANCEL};
    return r[ask("Merge the folders " + name + "?", "There is already a folder " + name + " in " + where +
                 ". Merging adds the files to it, and asks before replacing any.",
                 {"Merge", "Keep both", "Skip", "Cancel"}, -1, &all, "Do the same for all folders")];
  }
  if (!c.can_replace) {
    const C r[] = {C::KEEP_BOTH, C::SKIP, C::CANCEL};
    return r[ask(name + " already exists", "One is a file and the other is a folder, so it can't be replaced.",
                 {"Keep both", "Skip", "Cancel"}, -1, &all, "Do the same for all files")];
  }
  const C r[] = {C::SKIP, C::KEEP_BOTH, C::REPLACE, C::CANCEL};
  return r[ask("Replace " + name + "?", "It already exists in " + where + ".\n\nThere now:  " + line(c.dst_size, c.dst_time) +
               "\nNew:  " + line(c.src_size, c.src_time) + (c.src_time > c.dst_time ? "  (newer)" : c.src_time < c.dst_time ? "  (older)" : ""),
               {"Skip", "Keep both", "Replace", "Cancel"}, 2, &all, "Do the same for all files")];
}

void MainWin::start(std::shared_ptr<ops::Job> job, const std::string &title, const std::string &undo_label) {
  auto r = std::make_shared<Running>();
  r->job = job;
  r->title = title;
  r->started = r->last_at = now_s();
  job->on_clash = [](const ops::ClashInfo &c, bool &all) {
    return on_window<ops::Clash>([&] { return ask_clash(c, all); });
  };
  job->on_fail = [](const std::string &path, const std::string &why, bool &all) {
    return on_window<ops::Fail>([&] {
      const ops::Fail a[] = {ops::Fail::SKIP, ops::Fail::RETRY, ops::Fail::CANCEL};
      return a[ask("Problem with \"" + base_of(path) + "\"", why + "\n\n" + path, {"Skip", "Try again", "Cancel"}, -1, &all,
                   "Skip all further problems")];
    });
  };
  strip->jobs.push_back(r);
  if (strip->jobs.size() == 1) later([this] { tick(); }, 0.2);
  std::thread([=] {
    job->run();
    on_ui([=] { finished(r, undo_label); });
  }).detach();
}

void MainWin::tick() {
  if (strip->jobs.empty()) return;
  strip->tick();
  if (strip->wanted_h() != (strip->visible() ? strip->h() : 0)) layout();
  later([this] { tick(); }, 0.2);
}

void MainWin::finished(std::shared_ptr<Running> r, const std::string &undo_label) {
  auto &v = strip->jobs;
  v.erase(std::find(v.begin(), v.end(), r));
  if (strip->visible()) layout();
  ops::Undo u = r->job->undo;
  u.label = undo_label;
  remember(u);
  for (Pane *p : panes) {
    if (!p->tab() || !p->visible()) continue;
    std::vector<std::string> names;
    for (auto &path : r->job->results) if (parent_of(path) == p->tab()->path) names.push_back(base_of(path));
    if (!names.empty()) p->tab()->select_after = names;
    p->reload();
  }
}

void MainWin::remember(ops::Undo u) {
  if (u.empty()) return;
  undos.push_back(std::move(u));
  if (undos.size() > 20) undos.erase(undos.begin());
  build_menu();
}

void MainWin::undo() {
  if (undos.empty()) return;
  ops::Undo u = undos.back();
  undos.pop_back();
  build_menu();
  start(std::make_shared<ops::Job>(u), "Undoing " + u.label, "");
}

void MainWin::transfer(ops::Kind k, const std::vector<std::string> &items, const std::string &dest) {
  if (items.empty()) return;
  bool move = k == ops::MOVE;
  start(std::make_shared<ops::Job>(k, items, dest), (move ? "Moving " : "Copying ") + things(items) + " to \"" + base_of(dest) + "\"",
        (move ? "moving " : "copying ") + things(items));
}

void MainWin::clip(bool cut) {
  auto t = pane()->targets();
  if (t.empty()) return;
  set_clip({t, cut});
  std::string s;
  for (auto &p : t) s += (s.empty() ? "" : "\n") + p;
  copy_text(s);  // so the paths can be pasted in a terminal or an editor
  for (Pane *p : panes) p->view->redraw();
}

void MainWin::paste(const std::string &dest) {
  Clip c = get_clip();
  if (c.paths.empty()) return;
  if (c.cut) { set_clip({}); for (Pane *p : panes) p->view->redraw(); }
  transfer(c.cut ? ops::MOVE : ops::COPY, c.paths, dest);
}

void MainWin::trash() {
  auto t = pane()->targets();
  if (!t.empty()) start(std::make_shared<ops::Job>(ops::TRASH, t), "Moving " + things(t) + " to the trash", "deleting " + things(t));
}

void MainWin::erase() {
  auto t = pane()->targets();
  if (t.empty()) return;
  if (ask("Delete " + things(t) + " for good?", "This can't be undone. Press Delete without Shift to use the trash.",
          {"Delete", "Cancel"}, 0) != 0) return;
  start(std::make_shared<ops::Job>(ops::DELETE, t), "Deleting " + things(t), "");
}

void MainWin::rename() {
  auto t = pane()->targets();
  if (t.size() != 1) return;
  Pane *p = pane();
  std::string from = t[0], dir = parent_of(from), old = base_of(from), now = old;
  if (!ask_name("Rename \"" + old + "\"", old, !is_dir(from), "Rename", [&](const std::string &n) {
        std::string err = ops::rename_item(from, join(dir, n));
        if (err.empty()) now = n;
        return err;
      }) || now == old) return;
  ops::Undo u;
  u.label = "renaming \"" + old + "\"";
  u.moved = {{from, join(dir, now)}};
  remember(u);
  if (p->tab()->path == dir) p->tab()->select_after = {now};
  p->reload();
}

void MainWin::new_folder() {
  Pane *p = pane();
  std::string dir = p->tab()->path, made;
  if (!ask_name("New folder", "New folder", false, "Create", [&](const std::string &n) {
        std::string err = ops::make_folder(join(dir, n));
        if (err.empty()) made = n;
        return err;
      })) return;
  ops::Undo u;
  u.label = "creating \"" + made + "\"";
  u.folders = {join(dir, made)};
  remember(u);
  if (p->tab()->path == dir) p->tab()->select_after = {made};
  p->reload();
}

void MainWin::drag() {
  auto t = pane()->targets();
  if (t.empty()) return;
  std::string s = to_uris(t);
  Fl::copy(s.c_str(), (int)s.size(), 0);
  dragging = true;
  Fl::dnd();  // other programs are always offered a copy
  dragging = false;
}

// Within SpaceFL: move on the same disk, copy to another one; Ctrl copies,
// Shift moves. From other programs: always a copy.
void MainWin::drop(const std::string &dest, const std::string &text) {
  auto items = from_uris(text);
  if (items.empty() || std::find(items.begin(), items.end(), dest) != items.end()) return;
  struct stat a, b;
  bool same_disk = !stat(dest.c_str(), &a) && !lstat(items[0].c_str(), &b) && a.st_dev == b.st_dev;
  bool ctrl = Fl::event_state(FL_CTRL), shift = Fl::event_state(FL_SHIFT);
  bool move = dragging && !ctrl && (shift || same_disk);
  if (!ctrl && parent_of(items[0]) == dest) return;  // dropped where it already is
  // Not from inside the drag: questions would open while the mouse is held.
  later([=] { transfer(move ? ops::MOVE : ops::COPY, items, dest); });
}

void MainWin::quit() {
  if (!strip->jobs.empty()) {
    if (ask("Stop and quit?", "Files are still being copied, moved or deleted. What is finished stays; originals of an unfinished move are kept.",
            {"Keep going", "Stop and quit"}, 1) != 1 ) return;
    for (auto &r : strip->jobs) r->job->cancel();
    while (!strip->jobs.empty()) Fl::wait(0.1);  // lets them tidy up
  }
  hide();
}

// ---------------------------------------------------------------- session

static Fl_Preferences &prefs() {
  static Fl_Preferences p(Fl_Preferences::USER_L, "spacefl", "spacefl");
  return p;
}

void MainWin::save_soon() {
  static bool pending = false;
  if (pending) return;
  pending = true;
  later([this] { pending = false; save(); }, 1.0);
}

void MainWin::save() {
  Fl_Preferences &p = prefs();
  p.set("hidden", opt.hidden);
  p.set("sort", opt.sort);
  p.set("reversed", opt.desc);
  p.set("details", opt.details);
  p.set("dark", opt.dark);
  p.set("sidebar", side_on);
  p.set("sidebar_width", side_w);
  if (keep_session && shown()) {
    p.set("maximized", (int)maximize_active());
    if (!maximize_active()) { p.set("w", w()); p.set("h", h()); }
    p.set("split", split);
    p.set("ratio", ratio);
    p.set("active", active);
    for (int k = 0; k < 2; k++) {
      Fl_Preferences g(p, k ? "right" : "left");
      g.clear();
      g.set("count", (int)panes[k]->tabs.size());
      g.set("current", panes[k]->bar->current);
      for (size_t i = 0; i < panes[k]->tabs.size(); i++)
        g.set(Fl_Preferences::Name("tab%d", (int)i), panes[k]->tabs[i]->path.c_str());
    }
  }
  p.flush();
}

void MainWin::restore(int argc, char **argv) {
  Fl_Preferences &p = prefs();
  int v;
  p.get("hidden", v, 1); opt.hidden = v;
  p.get("sort", v, BY_NAME); opt.sort = std::max(0, std::min(3, v));
  p.get("reversed", v, 0); opt.desc = v;
  p.get("details", v, 0); opt.details = v;
  p.get("sidebar", v, 1); side_on = v;
  p.get("sidebar_width", side_w, 157);
  std::vector<std::pair<std::string, std::string>> want;  // folder, name to select
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    char *abs = realpath(a.c_str(), nullptr);
    if (!abs) { fprintf(stderr, "spacefl: %s: no such file or folder\n", argv[i]); continue; }
    a = abs;
    free(abs);
    if (is_dir(a)) want.push_back({a, ""}); else want.push_back({parent_of(a), base_of(a)});
  }
  keep_session = want.empty();
  if (keep_session) {
    p.get("split", v, 0); split = v;
    p.get("ratio", ratio, 0.5);
    p.get("active", active, 0);
    active = split && active == 1;
    for (int k = 0; k < 2; k++) {
      Fl_Preferences g(p, k ? "right" : "left");
      int n, cur;
      g.get("count", n, 0);
      g.get("current", cur, 0);
      for (int i = 0; i < n && i < 100; i++) {
        char *s = nullptr;
        g.get(Fl_Preferences::Name("tab%d", i), s, "");
        // Folders that are gone (or on an unplugged disk) are skipped.
        if (s && *s && is_dir(s)) panes[k]->add_tab(s, false);
        else if (i < cur) cur--;
        free(s);
      }
      panes[k]->bar->current = std::max(0, std::min(cur, (int)panes[k]->tabs.size() - 1));
    }
  }
  for (auto &d : want) {
    panes[0]->add_tab(d.first, false);
    if (!d.second.empty()) panes[0]->tabs.back()->select_after = {d.second};
  }
  if (panes[0]->tabs.empty()) panes[0]->add_tab(home(), false);
  if (split && panes[1]->tabs.empty()) panes[1]->add_tab(home(), false);
}

// Another program changed the folder on screen.
static void folder_changed(int fd, void *) {
  alignas(inotify_event) char buf[16384];
  static bool pending[2];
  for (ssize_t n; (n = read(fd, buf, sizeof buf)) > 0;) {
    for (char *p = buf; p < buf + n;) {
      auto *ev = (inotify_event *)p;
      p += sizeof *ev + ev->len;
      for (int k = 0; k < 2; k++)
        if (win->panes[k]->watch == ev->wd && !pending[k] && !(ev->mask & IN_IGNORED)) {
          pending[k] = true;  // one reload for a burst of changes
          later([k] { pending[k] = false; if (win->panes[k]->visible()) win->panes[k]->reload(); }, 0.3);
        }
    }
  }
}

// Ctrl+Tab and friends, before FLTK uses Tab to move the focus.
static int dispatch(int e, Fl_Window *w) {
  if (e == FL_KEYBOARD && w == win && win->pane()->tab()) {
    int k = Fl::event_key(), n = (int)win->pane()->tabs.size(), cur = win->pane()->bar->current;
    bool ctrl = Fl::event_state(FL_CTRL), alt = Fl::event_state(FL_ALT), shift = Fl::event_state(FL_SHIFT);
    int step = 0;
    if (ctrl && !alt && k == FL_Tab) step = shift ? -1 : 1;
    if (ctrl && !alt && k == FL_Page_Down) step = 1;
    if (ctrl && !alt && k == FL_Page_Up) step = -1;
    if (step) { win->pane()->show_tab((cur + step + n) % n); return 1; }
    if (alt && !ctrl && k >= '1' && k <= '9') { if (k - '1' < n) win->pane()->show_tab(k - '1'); return 1; }
    if (k == FL_Tab && !ctrl && !alt && win->split && Fl::focus() != win->location) {
      win->panes[!win->active]->view->take_focus();
      return 1;
    }
  }
  return Fl::handle_(e, w);
}

int main(int argc, char **argv) {
  setlocale(LC_ALL, "");
  setlocale(LC_NUMERIC, "C");
  Fl::lock();  // lets worker threads call Fl::awake()

  static std::string f = desktop_look().font, fb = f + " Bold";
  fs = desktop_look().font_px;
  Fl::set_font(FL_HELVETICA, f.c_str());
  Fl::set_font(FL_HELVETICA_BOLD, fb.c_str());
  FL_NORMAL_SIZE = fs;
  Fl::scheme("gtk+");
  Fl::menu_linespacing(10);
  Fl::set_boxtype(MENU_BOX, [](int x, int y, int w, int h, Fl_Color c) {
    fl_color(c); fl_rectf(x, y, w, h);
    fl_color(color::line); fl_rect(x, y, w, h);
  }, 1, 1, 2, 2);
  inotify_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);

  int w, h, max;
  prefs().get("w", w, 1100);
  prefs().get("h", h, 700);
  prefs().get("maximized", max, 1);
  int dark;
  prefs().get("dark", dark, 0);
  opt.dark = dark;
  set_dark(opt.dark);
  fade_to = color::bg;
  win = new MainWin(std::max(420, w), std::max(260, h));
  win->xclass("spacefl");
  if (auto *im = dynamic_cast<Fl_RGB_Image *>(icon({"spacefl", "system-file-manager", "folder"}, 48))) win->icon(im);
  win->callback([](Fl_Widget *, void *) { win->quit(); });
  win->restore(argc, argv);
  win->refresh_places();
  win->layout();
  win->show();
  if (max) win->maximize();
  Fl::event_dispatch(dispatch);
  if (inotify_fd >= 0) Fl::add_fd(inotify_fd, FL_READ, folder_changed);
  for (int k = 0; k < 2; k++)
    if (k == 0 || win->split) win->panes[k]->show_tab(win->panes[k]->bar->current);
  win->sync();
  win->pane()->view->take_focus();
  watch_devices([] {
    static bool pending = false;
    if (pending) return;
    pending = true;
    later([] { pending = false; win->refresh_places(); }, 0.2);
  });
  while (win->shown() && Fl::wait() >= 0) {}
  _exit(0);  // workers may still be reading a slow disk
}
