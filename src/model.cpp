// model.cpp - see model.h
#include "model.h"

#include <FL/Fl.H>
#include <gio/gio.h>
#include <gio/gdesktopappinfo.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <clocale>
#include <cstring>
#include <fstream>
#include <map>
#include <thread>

Options opt;

static std::string take(char *s) { std::string r = s ? s : ""; g_free(s); return r; }
static std::string take_error(GError *e) {
  std::string r = e ? e->message : "Unknown error";
  if (e) g_error_free(e);
  return r;
}

void on_ui(std::function<void()> fn) {
  auto *p = new std::function<void()>(std::move(fn));
  auto run = [](void *v) { auto *f = (std::function<void()> *)v; (*f)(); delete f; };
  // awake() fails when its queue is full: wait rather than lose the message.
  while (Fl::awake(run, p) != 0) g_usleep(2000);
}

std::string home() { return g_get_home_dir(); }
std::string parent_of(const std::string &p) { return take(g_path_get_dirname(p.c_str())); }
std::string base_of(const std::string &p) { return p == "/" ? "/" : take(g_path_get_basename(p.c_str())); }
std::string join(const std::string &d, const std::string &n) { return d == "/" ? d + n : d + "/" + n; }
bool is_dir(const std::string &p) { struct stat s; return !stat(p.c_str(), &s) && S_ISDIR(s.st_mode); }

std::string human(int64_t n, bool with_bytes) {
  // The program runs with C numbers; only here does the user's grouping matter.
  setlocale(LC_NUMERIC, "");
  std::string r = take(g_format_size_full(n, (GFormatSizeFlags)(G_FORMAT_SIZE_IEC_UNITS |
                                 (with_bytes ? G_FORMAT_SIZE_LONG_FORMAT : 0))));
  setlocale(LC_NUMERIC, "C");
  return r;
}

std::string describe(const std::string &type) {
  static std::map<std::string, std::string> cache;
  auto it = cache.find(type);
  if (it == cache.end()) it = cache.emplace(type, take(g_content_type_get_description(type.c_str()))).first;
  return it->second;
}

// ---------------------------------------------------------------- folders

static std::string sort_key(const std::string &name) {
  std::string valid = take(g_utf8_make_valid(name.c_str(), -1));
  std::string low = take(g_utf8_casefold(valid.c_str(), -1));
  return take(g_utf8_collate_key_for_filename(low.c_str(), -1));
}

void Tab::arrange() {
  std::string cur = cursor >= 0 && cursor < (int)view.size() && view[cursor] < (int)all.size()
                        ? all[view[cursor]].name : "";
  view.clear();
  for (int i = 0; i < (int)all.size(); i++) {
    if (opt.hidden || !all[i].hidden()) view.push_back(i);
    else all[i].sel = false;
  }
  std::sort(view.begin(), view.end(), [&](int a, int b) {
    const Entry &x = all[a], &y = all[b];
    if (x.dir != y.dir) return x.dir;  // folders first, always
    int c = 0;
    if (opt.sort == BY_SIZE && !x.dir) c = x.size < y.size ? -1 : x.size > y.size;
    else if (opt.sort == BY_DATE) c = x.mtime < y.mtime ? -1 : x.mtime > y.mtime;
    else if (opt.sort == BY_TYPE) c = x.type.compare(y.type);
    if (!c) c = x.key.compare(y.key);
    if (!c) c = x.name.compare(y.name);
    return opt.desc ? c > 0 : c < 0;
  });
  cursor = anchor = -1;
  if (!cur.empty())
    for (int i = 0; i < (int)view.size(); i++)
      if (all[view[i]].name == cur) cursor = anchor = i;
}

std::vector<int> Tab::selected() const {
  std::vector<int> r;
  for (int i : view) if (all[i].sel) r.push_back(i);
  return r;
}

struct Listing {
  std::vector<Entry> entries;
  std::string error;
  int64_t free_space = -1;
};

static Listing read_folder(const std::string &path) {
  Listing out;
  GFile *dir = g_file_new_for_path(path.c_str());
  GError *err = nullptr;
  GFileEnumerator *en = g_file_enumerate_children(dir,
      "standard::name,standard::type,standard::size,standard::is-symlink,"
      "standard::fast-content-type,time::modified,access::can-read,access::can-execute",
      G_FILE_QUERY_INFO_NONE, nullptr, &err);
  if (!en) { out.error = take_error(err); g_object_unref(dir); return out; }
  while (GFileInfo *fi = g_file_enumerator_next_file(en, nullptr, &err)) {
    Entry e;
    e.name = g_file_info_get_name(fi);
    e.key = sort_key(e.name);
    e.dir = g_file_info_get_file_type(fi) == G_FILE_TYPE_DIRECTORY;
    e.link = g_file_info_get_attribute_boolean(fi, "standard::is-symlink");
    e.size = g_file_info_get_attribute_uint64(fi, "standard::size");
    e.mtime = (int64_t)g_file_info_get_attribute_uint64(fi, "time::modified");
    bool r = g_file_info_get_attribute_boolean(fi, "access::can-read");
    bool x = g_file_info_get_attribute_boolean(fi, "access::can-execute");
    e.denied = !r || (e.dir && !x);
    const char *ct = g_file_info_get_attribute_string(fi, "standard::fast-content-type");
    e.type = e.dir ? "inode/directory" : ct ? ct : "application/octet-stream";
    // The name says nothing: look inside, but only at regular files (never at pipes).
    if (e.type == "application/octet-stream" && r && g_file_info_get_file_type(fi) == G_FILE_TYPE_REGULAR) {
      GFile *f = g_file_get_child(dir, e.name.c_str());
      if (GFileInfo *more = g_file_query_info(f, "standard::content-type", G_FILE_QUERY_INFO_NONE, nullptr, nullptr)) {
        if (const char *c = g_file_info_get_attribute_string(more, "standard::content-type")) e.type = c;
        g_object_unref(more);
      }
      g_object_unref(f);
    }
    GIcon *ic = g_content_type_get_icon(e.type.c_str());
    if (G_IS_THEMED_ICON(ic))
      for (const char *const *n = g_themed_icon_get_names(G_THEMED_ICON(ic)); *n; n++) e.icons.push_back(*n);
    if (ic) g_object_unref(ic);
    out.entries.push_back(std::move(e));
    g_object_unref(fi);
  }
  if (err) out.error = take_error(err);
  g_object_unref(en);
  if (GFileInfo *fs = g_file_query_filesystem_info(dir, "filesystem::free", nullptr, nullptr)) {
    out.free_space = (int64_t)g_file_info_get_attribute_uint64(fs, "filesystem::free");
    g_object_unref(fs);
  }
  g_object_unref(dir);
  return out;
}

void load(const TabPtr &t, std::function<void()> done) {
  int gen = ++t->gen;
  std::weak_ptr<Tab> weak = t;
  std::string path = t->path;
  std::thread([=] {
    auto res = std::make_shared<Listing>(read_folder(path));
    on_ui([=] {
      TabPtr t = weak.lock();
      if (!t || t->gen != gen) return;  // closed, or moved on
      std::vector<std::string> keep;
      if (t->loaded)
        for (int i : t->selected()) keep.push_back(t->all[i].name);
      if (!t->select_after.empty()) keep = t->select_after;
      std::sort(keep.begin(), keep.end());
      std::string cur = t->cursor >= 0 && t->cursor < (int)t->view.size() ? t->all[t->view[t->cursor]].name : "";
      if (!t->select_after.empty()) cur = t->select_after.back();
      int was = t->cursor;
      t->all = std::move(res->entries);
      for (Entry &e : t->all) e.sel = std::binary_search(keep.begin(), keep.end(), e.name);
      t->error = res->error;
      t->free_space = res->free_space;
      t->loaded = true;
      t->cursor = -1;
      t->view.clear();
      t->arrange();
      for (int i = 0; i < (int)t->view.size(); i++)
        if (t->all[t->view[i]].name == cur) t->cursor = t->anchor = i;
      // The file under the cursor is gone: stay at that spot.
      if (t->cursor < 0 && was >= 0) t->cursor = t->anchor = std::min(was, (int)t->view.size() - 1);
      done();
    });
  }).detach();
}

// ---------------------------------------------------------------- places and devices

static GVolumeMonitor *monitor() {
  static GVolumeMonitor *m = g_volume_monitor_get();
  return m;
}

static std::string icon_name(GIcon *ic, const char *fallback) {
  std::string r = fallback;
  if (G_IS_THEMED_ICON(ic)) r = g_themed_icon_get_names(G_THEMED_ICON(ic))[0];
  if (ic) g_object_unref(ic);
  return r;
}

static std::string mount_path(GMount *m) {
  GFile *f = g_mount_get_root(m);
  std::string p = take(g_file_get_path(f));
  g_object_unref(f);
  return p;
}

std::vector<Place> read_places() {
  std::vector<Place> out;
  auto add = [&](std::string label, std::string path, std::string icon) {
    Place p;
    p.label = label; p.path = path; p.icon = icon;
    p.bad = access(path.c_str(), R_OK | X_OK) != 0;
    out.push_back(p);
  };
  Place h; h.header = true; h.label = "Places";
  out.push_back(h);
  add(base_of(home()), home(), "go-home");
  const char *desk = g_get_user_special_dir(G_USER_DIRECTORY_DESKTOP);
  if (desk && desk != home()) add(base_of(desk), desk, "user-desktop");
  std::ifstream in(std::string(g_get_user_config_dir()) + "/gtk-3.0/bookmarks");
  for (std::string line; std::getline(in, line);) {
    size_t sp = line.find(' ');
    std::string path = take(g_filename_from_uri(line.substr(0, sp).c_str(), nullptr, nullptr));
    if (path.empty()) continue;  // network bookmarks: not supported yet
    if (path.size() > 1 && path.back() == '/') path.pop_back();
    add(sp == std::string::npos ? base_of(path) : line.substr(sp + 1), path, "folder");
  }
  h.label = "Devices";
  std::vector<Place> dev;
  GList *vols = g_volume_monitor_get_volumes(monitor());
  for (GList *l = vols; l; l = l->next) {
    GVolume *v = G_VOLUME(l->data);
    Place p;
    p.label = take(g_volume_get_name(v));
    p.icon = icon_name(g_volume_get_icon(v), "drive-harddisk");
    if (GMount *m = g_volume_get_mount(v)) { p.path = mount_path(m); p.mount = m; }
    p.volume = v;
    dev.push_back(p);  // keeps its references: places live as long as the program needs them
  }
  g_list_free(vols);
  GList *mounts = g_volume_monitor_get_mounts(monitor());
  for (GList *l = mounts; l; l = l->next) {
    GMount *m = G_MOUNT(l->data);
    GVolume *v = g_mount_get_volume(m);
    std::string path = mount_path(m);
    if (v || g_mount_is_shadowed(m) || path.empty()) { if (v) g_object_unref(v); g_object_unref(m); continue; }
    Place p;
    p.label = take(g_mount_get_name(m)); p.path = path; p.mount = m;
    p.icon = icon_name(g_mount_get_icon(m), "drive-harddisk");
    dev.push_back(p);
  }
  g_list_free(mounts);
  if (!dev.empty()) { out.push_back(h); out.insert(out.end(), dev.begin(), dev.end()); }
  return out;
}

static std::function<void()> devices_changed;
static void pump(void *) {  // GIO reports device changes through the GLib loop
  for (int i = 0; i < 50 && g_main_context_iteration(nullptr, FALSE); i++) {}
  Fl::repeat_timeout(0.3, pump);
}

void watch_devices(std::function<void()> changed) {
  devices_changed = std::move(changed);
  for (const char *s : {"volume-added", "volume-removed", "volume-changed", "mount-added", "mount-removed"})
    g_signal_connect(monitor(), s, G_CALLBACK(+[](GVolumeMonitor *, gpointer, gpointer) { devices_changed(); }), nullptr);
  Fl::add_timeout(0.3, pump);
}

void mount_volume(void *volume, std::function<void(std::string, std::string)> done) {
  using Done = std::function<void(std::string, std::string)>;
  g_volume_mount(G_VOLUME(volume), G_MOUNT_MOUNT_NONE, nullptr, nullptr, +[](GObject *o, GAsyncResult *r, gpointer d) {
    Done *done = (Done *)d;
    GError *e = nullptr;
    std::string path, err;
    if (!g_volume_mount_finish(G_VOLUME(o), r, &e)) err = take_error(e);
    else if (GMount *m = g_volume_get_mount(G_VOLUME(o))) { path = mount_path(m); g_object_unref(m); }
    (*done)(path, err);
    delete done;
  }, new Done(std::move(done)));
}

void unmount(void *mount, std::function<void(std::string)> done) {
  using Done = std::function<void(std::string)>;
  g_mount_unmount_with_operation(G_MOUNT(mount), G_MOUNT_UNMOUNT_NONE, nullptr, nullptr, +[](GObject *o, GAsyncResult *r, gpointer d) {
    Done *done = (Done *)d;
    GError *e = nullptr;
    (*done)(g_mount_unmount_with_operation_finish(G_MOUNT(o), r, &e) ? "" : take_error(e));
    delete done;
  }, new Done(std::move(done)));
}

// ---------------------------------------------------------------- opening things

static std::string launch(GAppInfo *app, const std::vector<std::string> &paths) {
  GList *files = nullptr;
  for (auto &p : paths) files = g_list_append(files, g_file_new_for_path(p.c_str()));
  GError *e = nullptr;
  bool ok = g_app_info_launch(app, files, nullptr, &e);
  g_list_free_full(files, g_object_unref);
  return ok ? "" : take_error(e);
}

std::string open_file(const std::string &path) {
  GFile *f = g_file_new_for_path(path.c_str());
  GError *e = nullptr;
  GAppInfo *app = g_file_query_default_handler(f, nullptr, &e);
  g_object_unref(f);
  if (!app) return take_error(e);
  std::string err = launch(app, {path});
  g_object_unref(app);
  return err;
}

std::vector<AppChoice> apps_for(const std::string &type) {
  std::vector<AppChoice> out;
  GList *l = g_app_info_get_all_for_type(type.c_str());
  for (GList *i = l; i; i = i->next) {
    GAppInfo *a = G_APP_INFO(i->data);
    if (g_app_info_get_id(a)) out.push_back({g_app_info_get_display_name(a), g_app_info_get_id(a)});
  }
  g_list_free_full(l, g_object_unref);
  return out;
}

std::string open_with(const std::string &id, const std::vector<std::string> &paths) {
  GDesktopAppInfo *a = g_desktop_app_info_new(id.c_str());
  if (!a) return "This application is no longer installed.";
  std::string err = launch(G_APP_INFO(a), paths);
  g_object_unref(a);
  return err;
}

void open_terminal(const std::string &dir) {
  const char *exo[] = {"exo-open", "--launch", "TerminalEmulator", nullptr};
  const char *alt[] = {"x-terminal-emulator", nullptr};
  if (!g_spawn_async(dir.c_str(), (char **)exo, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr, nullptr, nullptr))
    g_spawn_async(dir.c_str(), (char **)alt, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr, nullptr, nullptr);
}

// ---------------------------------------------------------------- clipboard

static Clip local_clip;
static std::string clip_file() {
  const char *dir = g_getenv("XDG_RUNTIME_DIR");
  return dir && *dir ? std::string(dir) + "/spacefl-clipboard" : "";
}

void set_clip(const Clip &c) {
  local_clip = c;
  if (clip_file().empty()) return;
  std::string s = c.cut ? "cut" : "copy";
  for (auto &p : c.paths) s += '\0' + p;
  g_file_set_contents_full(clip_file().c_str(), s.data(), (gssize)s.size(), G_FILE_SET_CONTENTS_CONSISTENT, 0600, nullptr);
}

Clip get_clip() {
  char *data = nullptr;
  gsize n = 0;
  if (clip_file().empty() || !g_file_get_contents(clip_file().c_str(), &data, &n, nullptr)) return local_clip;
  std::string s(data, n);
  g_free(data);
  Clip c;
  c.cut = s.compare(0, 3, "cut") == 0;
  for (size_t at = s.find('\0'); at != std::string::npos;) {
    size_t end = s.find('\0', at + 1);
    std::string p = s.substr(at + 1, end == std::string::npos ? end : end - at - 1);
    if (!p.empty() && p[0] == '/') c.paths.push_back(p);
    at = end;
  }
  return c;
}

bool is_cut(const std::string &path) {
  return local_clip.cut && std::find(local_clip.paths.begin(), local_clip.paths.end(), path) != local_clip.paths.end();
}

std::string to_uris(const std::vector<std::string> &paths) {
  std::string s;
  for (auto &p : paths) s += take(g_filename_to_uri(p.c_str(), nullptr, nullptr)) + "\r\n";
  return s;
}

std::vector<std::string> from_uris(const std::string &text) {
  std::vector<std::string> out;
  for (size_t i = 0; i < text.size();) {
    size_t e = text.find_first_of("\r\n", i);
    if (e == std::string::npos) e = text.size();
    std::string line = text.substr(i, e - i);
    if (line.compare(0, 7, "file://") == 0) {
      std::string p = take(g_filename_from_uri(line.c_str(), nullptr, nullptr));
      while (p.size() > 1 && p.back() == '/') p.pop_back();
      if (!p.empty()) out.push_back(p);
    }
    i = e + 1;
  }
  return out;
}

void new_window(const std::string &dir) {
  std::string self = take(g_file_read_link("/proc/self/exe", nullptr));
  const char *argv[] = {self.c_str(), dir.c_str(), nullptr};
  g_spawn_async(nullptr, (char **)argv, nullptr, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, nullptr);
}
