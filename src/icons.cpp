// icons.cpp - see icons.h
#include "icons.h"

#include <FL/Fl.H>
#include <FL/Fl_PNG_Image.H>
#include <FL/Fl_SVG_Image.H>
#include <glib.h>
#include <unistd.h>

#include <algorithm>
#include <fstream>
#include <map>
#include <regex>
#include <sstream>

static std::string slurp(const std::string &p) {
  std::ifstream f(p);
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}

// Xfce's settings first, then GTK's settings.ini, then sane defaults.
const DesktopLook &desktop_look() {
  static DesktopLook look = [] {
    std::string cfg = g_get_user_config_dir(), font;
    DesktopLook l;
    std::string xs = slurp(cfg + "/xfce4/xfconf/xfce-perchannel-xml/xsettings.xml");
    std::string ini = slurp(cfg + "/gtk-3.0/settings.ini");
    auto find = [&](const char *xml, const char *key) {
      std::smatch m;
      if (std::regex_search(xs, m, std::regex(std::string("name=\"") + xml + "\"[^>]*value=\"([^\"]+)\""))) return m[1].str();
      if (std::regex_search(ini, m, std::regex(std::string(key) + "\\s*=\\s*([^\\n]+)"))) return m[1].str();
      return std::string();
    };
    l.icon_theme = find("IconThemeName", "gtk-icon-theme-name");
    font = find("FontName", "gtk-font-name");
    auto number = [&](const char *xml, const char *key) {
      std::string v = find(xml, key);
      return v.empty() ? -1 : atoi(v.c_str());
    };
    l.antialias = number("Antialias", "gtk-xft-antialias");
    l.hinting = number("Hinting", "gtk-xft-hinting");
    l.hint_style = find("HintStyle", "gtk-xft-hintstyle");
    l.rgba = find("RGBA", "gtk-xft-rgba");
    size_t sp = font.rfind(' ');
    double pt = sp == std::string::npos ? 0 : atof(font.c_str() + sp + 1);
    l.font = pt > 0 ? font.substr(0, sp) : "Sans";
    if (pt < 6 || pt > 30) pt = 10;
    l.font_px = (int)(pt * 96 / 72 + 0.5);
    return l;
  }();
  return look;
}

// Folders of the theme and everything it inherits, nearest first.
static const std::vector<std::string> &theme_dirs() {
  static std::vector<std::string> dirs = [] {
    std::vector<std::string> bases = {std::string(g_get_home_dir()) + "/.icons/",
                                      std::string(g_get_user_data_dir()) + "/icons/"};
    for (const char *const *d = g_get_system_data_dirs(); *d; d++) bases.push_back(std::string(*d) + "/icons/");
    std::vector<std::string> todo = {desktop_look().icon_theme, "elementary-xfce", "Adwaita", "hicolor"}, seen, out;
    for (size_t i = 0; i < todo.size() && i < 40; i++) {
      std::string t = todo[i];
      if (t.empty() || std::find(seen.begin(), seen.end(), t) != seen.end()) continue;
      seen.push_back(t);
      for (auto &b : bases) {
        std::string idx = slurp(b + t + "/index.theme");
        if (idx.empty()) continue;
        out.push_back(b + t + "/");
        std::smatch m;
        if (std::regex_search(idx, m, std::regex("\nInherits=([^\n]+)"))) {
          std::stringstream ss(m[1].str());
          size_t at = i + 1;
          for (std::string one; std::getline(ss, one, ',');) todo.insert(todo.begin() + at++, one);
        }
      }
    }
    return out;
  }();
  return dirs;
}

static std::string find_sized(const std::string &name, int size) {
  static const char *kinds[] = {"places", "mimetypes", "mimes", "devices", "actions", "apps", "emblems", "status"};
  std::string n = std::to_string(size), nn = n + "x" + n;
  for (auto &t : theme_dirs())
    for (const char *k : kinds)
      for (const std::string &d : {t + k + "/" + n, t + k + "/" + nn, t + n + "/" + k, t + nn + "/" + k, t + "scalable/" + k, t + k + "/scalable"})
        for (const char *ext : {".png", ".svg"}) {
          std::string f = d + "/" + name + ext;
          if (!access(f.c_str(), R_OK)) return f;
        }
  return "";
}

// The exact size if there is one, else the nearest useful one, scaled.
static std::string find_file(const std::string &name, int size) {
  for (int s : {size, 48, 64, 24, 16}) {
    std::string f = find_sized(name, s);
    if (!f.empty()) return f;
  }
  return "";
}

static Fl_Image *load_icon(const std::string &name, int size) {
  std::string f = find_file(name, size);
  if (f.empty()) return nullptr;
  Fl_RGB_Image *im = f.back() == 'g' && f[f.size() - 2] == 'v' ? (Fl_RGB_Image *)new Fl_SVG_Image(f.c_str())
                                                               : (Fl_RGB_Image *)new Fl_PNG_Image(f.c_str());
  if (im->fail()) { delete im; return nullptr; }
  if (im->w() != size || im->h() != size) im->scale(size, size, 1, 1);
  return im;
}

Fl_Color fade_to = FL_WHITE;

Fl_Image *icon(const std::vector<std::string> &names, int size, bool faded) {
  static std::map<std::string, Fl_Image *> cache;
  for (auto &n : names) {
    std::string key = n + (faded ? "~" + std::to_string(fade_to) + "~" : "@") + std::to_string(size);
    auto it = cache.find(key);
    if (it == cache.end()) {
      Fl_Image *im = load_icon(n, size);
      if (im && faded) im->color_average(fade_to, 0.65f);
      it = cache.emplace(key, im).first;
    }
    if (it->second) return it->second;
  }
  return nullptr;
}
