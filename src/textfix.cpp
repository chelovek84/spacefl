// textfix.cpp - sharp text.
//
// FLTK 1.4 draws text with Pango and Cairo, but gives Pango no font options,
// and puts the baseline at a fraction of a pixel. Letters then fall between
// pixels and look blurry next to GTK programs. FLTK has no setting for this,
// so two Pango functions it calls are wrapped here: definitions in the program
// win over those in shared libraries. If FLTK was built without Pango, nothing
// calls them.
#include "icons.h"

#include <dlfcn.h>
#include <pango/pangocairo.h>

#include <cmath>

extern "C" PangoContext *pango_font_map_create_context(PangoFontMap *map) {
  static auto real = (PangoContext * (*)(PangoFontMap *)) dlsym(RTLD_NEXT, "pango_font_map_create_context");
  PangoContext *c = real(map);
  const DesktopLook &look = desktop_look();
  cairo_font_options_t *o = cairo_font_options_create();
  cairo_font_options_set_hint_metrics(o, CAIRO_HINT_METRICS_ON);  // whole-pixel letter widths
  if (look.antialias == 0) cairo_font_options_set_antialias(o, CAIRO_ANTIALIAS_NONE);
  else if (look.rgba == "none") cairo_font_options_set_antialias(o, CAIRO_ANTIALIAS_GRAY);
  if (look.hinting == 0 || look.hint_style == "hintnone") cairo_font_options_set_hint_style(o, CAIRO_HINT_STYLE_NONE);
  else if (look.hint_style == "hintslight") cairo_font_options_set_hint_style(o, CAIRO_HINT_STYLE_SLIGHT);
  else if (look.hint_style == "hintmedium") cairo_font_options_set_hint_style(o, CAIRO_HINT_STYLE_MEDIUM);
  else if (look.hint_style == "hintfull") cairo_font_options_set_hint_style(o, CAIRO_HINT_STYLE_FULL);
  pango_cairo_context_set_font_options(c, o);
  cairo_font_options_destroy(o);
  pango_context_set_round_glyph_positions(c, TRUE);
  return c;
}

extern "C" void pango_cairo_show_layout(cairo_t *cr, PangoLayout *layout) {
  static auto real = (void (*)(cairo_t *, PangoLayout *))dlsym(RTLD_NEXT, "pango_cairo_show_layout");
  cairo_matrix_t m;
  cairo_get_matrix(cr, &m);
  if (m.xy != 0 || m.yx != 0) { real(cr, layout); return; }  // rotated text
  // Move the start of the baseline to a whole pixel.
  double x = 0, y = pango_layout_get_baseline(layout) / (double)PANGO_SCALE, dx, dy;
  cairo_user_to_device(cr, &x, &y);
  dx = std::round(x) - x;
  dy = std::round(y) - y;
  cairo_save(cr);
  cairo_device_to_user_distance(cr, &dx, &dy);
  cairo_translate(cr, dx, dy);
  real(cr, layout);
  cairo_restore(cr);
}
