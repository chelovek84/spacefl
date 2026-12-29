// icons.h - icons and font of the desktop's theme.
#pragma once
#include <FL/Fl_Image.H>
#include <string>
#include <vector>

struct DesktopLook {
  std::string icon_theme, font;
  int font_px;
  // How to draw letters; -1 or "" when the desktop doesn't say.
  int antialias = -1, hinting = -1;
  std::string hint_style, rgba;
};
const DesktopLook &desktop_look();

// First of `names` the theme has at `size` pixels; nullptr if none. Cached.
Fl_Image *icon(const std::vector<std::string> &names, int size, bool faded = false);
extern Fl_Color fade_to;  // the background faded icons blend into
