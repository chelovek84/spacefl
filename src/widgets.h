// widgets.h - everything drawn: tabs, file view, sidebar, toolbar buttons.
#pragma once
#include "model.h"

#include <FL/Fl_Button.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Scrollbar.H>

extern int fs;  // UI font size in pixels
// The colors in use: light by default, see set_dark().
namespace color {
extern Fl_Color bg, chrome, tabbar, tab_on, tab_text, line, text, muted, accent, sel, hover, band, danger, error;
}
void set_dark(bool on);
std::string ellipsize(const std::string &s, int w);

class ToolButton : public Fl_Button {
 public:
  ToolButton(const char *icon, const char *tip, std::function<void()> fn);
  void draw() override;
  int handle(int e) override;
 private:
  std::string icon_;
  std::function<void()> fn_;
  bool hover_ = false;
};

// The path field. Tab completes, Escape gives up.
class Location : public Fl_Input {
 public:
  Location();
  std::function<void(std::string)> on_go;
  std::function<void()> on_leave;
  void set_path(const std::string &p);
  void restyle();
  void draw() override;
  int handle(int e) override;
 private:
  std::string path_;
  void complete();
};

class TabBar : public Fl_Widget {
 public:
  TabBar();
  std::vector<TabPtr> *tabs = nullptr;
  int current = 0;
  bool focused = true;  // the active side of a split window
  std::function<void(int)> on_select, on_close;
  std::function<void()> on_new, on_moved;
  std::function<void(int)> on_menu;
  void reveal();  // scroll so the current tab is visible
  void draw() override;
  int handle(int e) override;
  void resize(int x, int y, int w, int h) override;
 private:
  int scroll_ = 0, hover_ = -1, drag_ = -1, close_down_ = -1;
  bool hover_close_ = false;
  std::vector<int> widths() const;
  int at(int mx, bool *on_x) const;
};

// The files. Compact: columns of icon + name, filled top to bottom.
// Details (opt.details): one row per file with size, type and date.
class FileView : public Fl_Group {
 public:
  FileView();
  TabPtr tab;
  std::function<void(int entry, bool new_tab)> on_open;
  std::function<void()> on_menu, on_select, on_focus;
  std::function<void()> on_drag;    // the selection is being dragged
  std::function<void(std::string text, int entry)> on_drop;  // entry: folder, -1 = this one
  std::function<void(int)> on_sort;  // a column header was clicked
  std::function<void(std::string)> on_path_typed;  // "/" or "~" starts a path
  void set_tab(TabPtr t);
  void restyle();
  void changed();         // entries or order changed
  void show_cursor();
  void select_all(bool invert = false);
  void draw() override;
  int handle(int e) override;
  void resize(int x, int y, int w, int h) override;
 private:
  Fl_Scrollbar *bar_;
  int rows_ = 1, content_w_ = 0;
  std::vector<int> col_x_;   // left edge of every column, plus the end
  int hover_ = -1;
  bool band_ = false;
  int push_ = -1, push_x_ = 0, push_y_ = 0;  // may become a drag
  bool reselect_ = false;     // plain click on a selected file: select it alone on release
  int drop_ = -2;             // view index under a drag, -1 = the folder itself, -2 = none
  int bx0_ = 0, by0_ = 0, bx1_ = 0, by1_ = 0;  // rubber band, in content coordinates
  std::vector<char> before_band_;
  std::string typed_;
  int ox() const, oy() const;  // where the content's origin is on screen
  int body_h() const;
  void header(int xs[4], int ws[4]) const;  // columns, by SortBy; width 0 = hidden
  void draw_details();
  void draw_icon(const Entry &e, int x, int y, int size);
  void layout();
  void cell(int i, int &x, int &y, int &w) const;
  int at(int mx, int my) const;
  void select_only(int i);
  void select_range(int a, int b);
  void move(int to, bool extend);
  void type(const char *text);
  void apply_band();
  static void typed_timeout(void *);
};

class Sidebar : public Fl_Widget {
 public:
  Sidebar();
  std::vector<Place> places;
  std::string current;
  std::function<void(const Place &, bool new_tab)> on_go;
  std::function<void(const Place &)> on_menu;
  std::function<void(const Place &, std::string text)> on_drop;
  void draw() override;
  int handle(int e) override;
 private:
  int hover_ = -1, scroll_ = 0, drop_ = -1;
  int row_h(int i) const { return places[i].header ? 26 : 34; }
  int total() const;
  int at(int my) const;
};

class StatusBar : public Fl_Widget {
 public:
  StatusBar() : Fl_Widget(0, 0, 10, 24) {}
  std::string text;
  void draw() override;
};
