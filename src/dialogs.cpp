// dialogs.cpp - see dialogs.h
#include "dialogs.h"

#include "widgets.h"

#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <chrono>

double now_s() {
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
}

namespace {
class DButton : public Fl_Button {
 public:
  bool primary, danger;
  DButton(int x, int y, int w, int h, const char *l, bool p, bool d) : Fl_Button(x, y, w, h), primary(p), danger(d) { copy_label(l); }
  void draw() override {
    Fl_Color c = danger ? color::danger : primary ? color::sel : color::bg;
    if (value()) c = fl_color_average(c, FL_BLACK, 0.85f);
    fl_color(color::chrome); fl_rectf(x(), y(), w(), h());
    fl_color(Fl::focus() == this ? color::text : primary || danger ? c : color::line);
    fl_rounded_rectf(x(), y(), w(), h(), 5);
    fl_color(c); fl_rounded_rectf(x() + 1, y() + 1, w() - 2, h() - 2, 4);
    fl_font(FL_HELVETICA, fs);
    fl_color(primary || danger ? FL_WHITE : color::text);
    fl_draw(label(), x(), y(), w(), h(), FL_ALIGN_CENTER, nullptr, 0);
  }
};

class Check : public Fl_Button {
 public:
  Check(int x, int y, int w, int h, const char *l) : Fl_Button(x, y, w, h, l) { type(FL_TOGGLE_BUTTON); }
  void draw() override {
    fl_color(color::chrome); fl_rectf(x(), y(), w(), h());
    int by = y() + (h() - 16) / 2;
    fl_color(value() || Fl::focus() == this ? color::accent : color::muted); fl_rounded_rectf(x(), by, 16, 16, 3);
    if (!value()) { fl_color(color::bg); fl_rounded_rectf(x() + 1, by + 1, 14, 14, 2); }
    else {
      fl_color(FL_WHITE); fl_line_style(FL_SOLID, 2);
      fl_line(x() + 4, by + 8, x() + 7, by + 11); fl_line(x() + 7, by + 11, x() + 12, by + 5);
      fl_line_style(0);
    }
    fl_font(FL_HELVETICA, fs); fl_color(color::text);
    fl_draw(label(), x() + 24, y(), w() - 24, h(), FL_ALIGN_LEFT | FL_ALIGN_INSIDE, nullptr, 0);
  }
};

struct Dialog : Fl_Double_Window {
  std::string title, message;
  int result = -1, escape = 0;
  std::vector<DButton *> buttons;
  Fl_Input *input = nullptr;
  std::string error;
  std::function<bool(int)> try_close;  // false keeps the dialog open
  int text_h = 0;

  Dialog(const std::string &t, const std::string &m, const std::vector<std::string> &bs, int danger, bool *check,
         const char *check_label, const std::string *value)
      : Fl_Double_Window(460, 100), title(t), message(m) {
    color(color::chrome);
    copy_label(t.c_str());
    fl_font(FL_HELVETICA, fs);
    int bw = 40;
    for (auto &b : bs) bw += std::max(84, (int)fl_width(b.c_str()) + 32) + 8;
    int W = std::max(460, bw), tw = W - 40;
    if (!m.empty()) fl_measure(m.c_str(), tw, text_h, 0);
    int y = 20 + 24 + (text_h ? text_h + 8 : 0);
    if (value) {
      input = new Fl_Input(20, y, W - 40, 30);
      input->box(FL_BORDER_BOX);
      input->color(color::bg);
      input->textsize(fs);
      input->textcolor(color::text);
      input->cursor_color(color::text);
      input->selection_color(color::sel);
      input->value(value->c_str());
      y += 30 + 24;  // with room for an error
    }
    Check *ck = nullptr;
    if (check) { ck = new Check(20, y + 4, W - 40, 24, check_label); y += 32; }
    y += 12;
    int x = W - 20;
    escape = (int)bs.size() - 1;
    buttons.resize(bs.size());
    // Rightmost is the first (Enter); Cancel sits at the left.
    for (int i = 0; i < (int)bs.size(); i++) {
      int w = std::max(84, (int)fl_width(bs[i].c_str()) + 32);
      x -= w;
      buttons[i] = new DButton(x, y, w, 32, bs[i].c_str(), i == 0 && danger != 0, i == danger);
      buttons[i]->callback([](Fl_Widget *w, void *d) {
        Dialog *me = (Dialog *)d;
        me->finish(int(std::find(me->buttons.begin(), me->buttons.end(), w) - me->buttons.begin()));
      }, this);
      x -= 8;
    }
    end();
    size(W, y + 32 + 20);
    set_modal();
    callback([](Fl_Widget *, void *d) { ((Dialog *)d)->finish(((Dialog *)d)->escape); }, this);
    // Centered on the main window, also when another dialog is open.
    Fl_Window *p = Fl::first_window();
    while (p && p->modal()) p = Fl::next_window(p);
    if (p) position(p->x() + (p->w() - W) / 2, p->y() + (p->h() - h()) / 3);
    box_ = ck;
  }
  Fl_Button *box_ = nullptr;
  int run(bool *check) {
    show();
    if (input) input->take_focus(); else buttons[0]->take_focus();
    while (result < 0) Fl::wait();
    if (check) *check = box_->value();
    hide();
    return result;
  }
  void finish(int i) {
    if (result >= 0) return;
    if (i != escape && try_close && !try_close(i)) { redraw(); return; }
    result = i;
  }
  void draw() override {
    Fl_Double_Window::draw();
    fl_font(FL_HELVETICA_BOLD, fs + 1);
    fl_color(color::text);
    fl_draw(ellipsize(title, w() - 40).c_str(), 20, 16, w() - 40, 22, FL_ALIGN_LEFT, nullptr, 0);
    fl_font(FL_HELVETICA, fs);
    if (text_h) fl_draw(message.c_str(), 20, 46, w() - 40, text_h, FL_ALIGN_LEFT | FL_ALIGN_TOP | FL_ALIGN_WRAP, nullptr, 0);
    if (!error.empty()) {
      fl_color(color::error);
      fl_draw(ellipsize(error, w() - 40).c_str(), 20, input->y() + 32, w() - 40, 20, FL_ALIGN_LEFT, nullptr, 0);
    }
  }
  int handle(int e) override {
    if (e == FL_KEYBOARD || e == FL_SHORTCUT) {
      int k = Fl::event_key();
      if (k == FL_Escape) { finish(escape); return 1; }
      if (k == FL_Enter || k == FL_KP_Enter) {
        int i = 0;
        for (int b = 0; b < (int)buttons.size(); b++) if (Fl::focus() == buttons[b]) i = b;
        finish(i);
        return 1;
      }
    }
    return Fl_Double_Window::handle(e);
  }
};
}  // namespace

int ask(const std::string &title, const std::string &message, const std::vector<std::string> &buttons, int danger,
        bool *check, const char *check_label) {
  Fl_Group::current(nullptr);
  Dialog d(title, message, buttons, danger, check, check_label, nullptr);
  return d.run(check);
}

void tell(const std::string &title, const std::string &message) { ask(title, message, {"OK"}); }

bool ask_name(const std::string &title, const std::string &value, bool select_stem, const std::string &ok,
              std::function<std::string(const std::string &)> commit) {
  Fl_Group::current(nullptr);
  Dialog d(title, "", {ok, "Cancel"}, -1, nullptr, nullptr, &value);
  size_t dot = select_stem ? value.rfind('.') : std::string::npos;
  bool stem = dot != std::string::npos && dot > 0;
  d.input->insert_position(stem ? (int)dot : (int)value.size(), 0);
  d.try_close = [&](int) {
    std::string v = d.input->value();
    if (v.empty()) d.error = "Type a name.";
    else if (v == "." || v == "..") d.error = "This name is reserved.";
    else if (v.find('/') != std::string::npos) d.error = "A name can't contain \"/\".";
    else d.error = commit(v);
    return d.error.empty();
  };
  return d.run(nullptr) == 0;
}

// ---------------------------------------------------------------- JobStrip

std::vector<std::shared_ptr<Running>> JobStrip::shown() const {
  std::vector<std::shared_ptr<Running>> r;
  for (auto &j : jobs) if (now_s() - j->started > 0.4) r.push_back(j);
  return r;
}

void JobStrip::tick() {
  double t = now_s();
  for (auto &j : jobs) {
    double dt = t - j->last_at;
    if (dt < 0.4) continue;
    int64_t d = j->job->done;
    double r = std::max<double>(0, d - j->last_done) / dt;
    j->rate = j->last_done && j->rate > 0 ? j->rate * 0.8 + r * 0.2 : r;
    j->last_done = d;
    j->last_at = t;
  }
  redraw();
}

void JobStrip::draw() {
  fl_color(color::chrome);
  fl_rectf(x(), y(), w(), h());
  int Y = y();
  for (auto &r : shown()) {
    ops::Job &j = *r->job;
    fl_color(color::line);
    fl_xyline(x(), Y, x() + w());
    fl_font(FL_HELVETICA, fs);
    int64_t total = j.total, done = j.done;
    std::string right;
    if (j.cancelled()) right = "Stopping\xE2\x80\xA6";
    else if (j.paused()) right = "Paused";
    else if (j.waiting) right = "Waiting for the other copy";
    else if (total > 0) {
      right = human(done) + " of " + human(total);
      if (r->rate > 1) {
        right += ", " + human((int64_t)r->rate) + "/s";
        int64_t left = (int64_t)((total - done) / r->rate) + 1;
        if (now_s() - r->started > 3 && left > 0 && left < 360000)
          right += left < 90 ? ", " + std::to_string(left) + " s left" : ", " + std::to_string((left + 59) / 60) + " min left";
      }
    } else if (j.count > 0) right = std::to_string(j.count) + " done";
    int rx = x() + w() - 76 - (int)fl_width(right.c_str());
    int base = Y + 6 + fl_height() - fl_descent();
    fl_color(color::muted);
    fl_draw(right.c_str(), (int)right.size(), rx, base);
    std::string cur = j.current();
    std::string left = r->title + (cur.empty() ? "" : "  \xE2\x80\x94  " + base_of(cur));
    left = ellipsize(left, rx - x() - 34);
    fl_color(color::text);
    fl_draw(left.c_str(), (int)left.size(), x() + 14, base);
    int bw = w() - 90;
    fl_color(color::line);
    fl_rectf(x() + 14, Y + 32, bw, 5);
    fl_color(j.paused() ? color::muted : color::accent);
    if (total > 0) fl_rectf(x() + 14, Y + 32, (int)(bw * std::min(1.0, (double)done / total)), 5);
    int cx = x() + w() - 50, cy = Y + 23;  // pause / resume
    fl_color(color::text);
    if (j.paused()) fl_polygon(cx - 4, cy - 6, cx - 4, cy + 6, cx + 6, cy);
    else { fl_rectf(cx - 5, cy - 6, 4, 12); fl_rectf(cx + 2, cy - 6, 4, 12); }
    cx = x() + w() - 22;
    fl_line_style(FL_SOLID, 2);
    fl_line(cx - 5, cy - 5, cx + 5, cy + 5);
    fl_line(cx - 5, cy + 5, cx + 5, cy - 5);
    fl_line_style(0);
    Y += 46;
  }
}

int JobStrip::handle(int e) {
  if (e == FL_ENTER) return 1;
  if (e != FL_PUSH) return Fl_Widget::handle(e);
  auto v = shown();
  int i = (Fl::event_y() - y()) / 46, right = x() + w() - Fl::event_x();
  if (i >= 0 && i < (int)v.size()) {
    if (right < 36) v[i]->job->cancel();
    else if (right < 66) v[i]->job->pause(!v[i]->job->paused());
    redraw();
  }
  return 1;
}
