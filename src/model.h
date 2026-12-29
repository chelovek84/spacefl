// model.h - folders, tabs, sorting. No widgets here.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct Entry {
  std::string name;
  std::string key;    // collation key for sorting by name
  std::string type;   // content type, "inode/directory"
  std::vector<std::string> icons;  // icon names, best first
  int64_t size = 0;
  int64_t mtime = 0;
  bool dir = false, link = false, denied = false;
  bool sel = false;
  int tw = -1;        // text width in pixels, measured when first shown
  bool hidden() const { return !name.empty() && name[0] == '.'; }
};

enum SortBy { BY_NAME, BY_SIZE, BY_TYPE, BY_DATE };

// The few settings there are. Global: every folder looks the same.
struct Options {
  bool hidden = true;
  int sort = BY_NAME;
  bool desc = false;
  bool dark = false;
  bool details = false;     // list with size, type and date instead of columns
};
extern Options opt;

struct Tab {
  std::string path;
  std::vector<std::string> back, fwd;
  std::vector<Entry> all;   // as read from disk
  std::vector<int> view;    // indices into `all`: filtered and sorted
  std::string error;
  std::vector<std::string> select_after;  // select these names once loaded
  bool loaded = false;
  int64_t free_space = -1;
  int gen = 0;              // ignores results of an older load
  int cursor = -1, anchor = -1, scroll = 0;  // cursor/anchor: view indices
  void arrange();           // rebuild `view` from opt
  std::vector<int> selected() const;  // indices into `all`
};
using TabPtr = std::shared_ptr<Tab>;

// Reads the folder on a worker thread; done() runs on the UI thread.
void load(const TabPtr &t, std::function<void()> done);
void on_ui(std::function<void()> fn);

struct Place {
  std::string label, path, icon;
  bool header = false, bad = false;
  void *volume = nullptr;   // GVolume to mount when path is empty
  void *mount = nullptr;    // GMount, for unmounting
};
std::vector<Place> read_places();
void watch_devices(std::function<void()> changed);
void mount_volume(void *volume, std::function<void(std::string path, std::string error)> done);
void unmount(void *mount, std::function<void(std::string error)> done);

std::string home();
std::string parent_of(const std::string &p);
std::string base_of(const std::string &p);
std::string join(const std::string &d, const std::string &n);
bool is_dir(const std::string &p);
std::string describe(const std::string &type);  // "text/plain" -> "plain text document"
std::string human(int64_t n, bool with_bytes = false);
std::string open_file(const std::string &path);  // default app; returns an error or ""
struct AppChoice { std::string name, id; };
std::vector<AppChoice> apps_for(const std::string &type);
std::string open_with(const std::string &id, const std::vector<std::string> &paths);
void open_terminal(const std::string &dir);
// Cut or copied files. Shared by all SpaceFL windows of this session.
struct Clip { std::vector<std::string> paths; bool cut = false; };
void set_clip(const Clip &c);
Clip get_clip();
bool is_cut(const std::string &path);  // cut in this window: drawn faded
std::string to_uris(const std::vector<std::string> &paths);
std::vector<std::string> from_uris(const std::string &text);  // files only
void new_window(const std::string &dir);
