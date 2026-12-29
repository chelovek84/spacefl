// dialogs.h - questions, and the strip that shows running copies.
#pragma once
#include "ops.h"

#include <FL/Fl_Widget.H>
#include <memory>

// Returns the button's index, or the last one (Cancel) for Escape. The first is
// what Enter does. `check` adds a check box with check_label.
int ask(const std::string &title, const std::string &message, const std::vector<std::string> &buttons,
        int danger = -1, bool *check = nullptr, const char *check_label = nullptr);
void tell(const std::string &title, const std::string &message);
// Asks for a name. `commit` does the work and returns an error to show, or "".
bool ask_name(const std::string &title, const std::string &value, bool select_stem, const std::string &ok,
              std::function<std::string(const std::string &)> commit);

struct Running {
  std::shared_ptr<ops::Job> job;
  std::string title;
  double started = 0, rate = 0, last_at = 0;
  int64_t last_done = 0;
};

class JobStrip : public Fl_Widget {
 public:
  JobStrip() : Fl_Widget(0, 0, 10, 10) { hide(); }
  std::vector<std::shared_ptr<Running>> jobs;
  std::vector<std::shared_ptr<Running>> shown() const;  // quick jobs stay invisible
  int wanted_h() const { return (int)shown().size() * 46; }
  void tick();  // refresh the speeds
  void draw() override;
  int handle(int e) override;
};
double now_s();
