// ops.cpp - see ops.h
#include "ops.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <algorithm>
#include <fstream>

namespace ops {
using std::string;

static string take(char *s) { string r = s ? s : ""; g_free(s); return r; }
static string dir_of(const string &p) { return take(g_path_get_dirname(p.c_str())); }
static string base(const string &p) { return take(g_path_get_basename(p.c_str())); }
static string join(const string &d, const string &n) { return d.back() == '/' ? d + n : d + "/" + n; }
static string real(const string &p) {
  char *r = realpath(p.c_str(), nullptr);
  string s = r ? r : "";
  free(r);
  return s;
}
static string why(int e) { return g_strerror(e); }
bool exists(const string &p) { struct stat s; return lstat(p.c_str(), &s) == 0; }

// rename() that refuses to overwrite.
static int move_new(const string &from, const string &to) {
  if (renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0) return 0;
  if (errno != EINVAL && errno != ENOSYS && errno != ENOTSUP) return errno;
  // A file system without that feature (some FUSE and network ones).
  if (exists(to)) return EEXIST;
  return rename(from.c_str(), to.c_str()) ? errno : 0;
}

static bool list(const string &dir, std::vector<string> &out) {
  DIR *d = opendir(dir.c_str());
  if (!d) return false;
  errno = 0;
  while (dirent *e = readdir(d)) {
    if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) out.push_back(e->d_name);
    errno = 0;
  }
  int err = errno;
  closedir(d);
  errno = err;
  return err == 0;
}

string free_name(const string &path, bool folder) {
  string d = dir_of(path), n = base(path), ext;
  size_t dot = folder ? string::npos : n.rfind('.');
  if (dot != string::npos && dot > 0) {
    size_t tar = n.rfind(".tar.");
    if (tar != string::npos && tar > 0 && tar + 4 == dot) dot = tar;
    ext = n.substr(dot);
    n.resize(dot);
  }
  for (int i = 1;; i++) {
    string mark = i == 1 ? " (copy)" : " (copy " + std::to_string(i) + ")";
    string stem = n;
    while (stem.size() + mark.size() + ext.size() > NAME_MAX && stem.size() > 1) {
      stem.pop_back();  // whole characters only
      while (stem.size() > 1 && (n[stem.size()] & 0xC0) == 0x80) stem.pop_back();
    }
    string p = join(d, stem + mark + ext);
    if (!exists(p)) return p;
  }
}

string rename_item(const string &from, const string &to) {
  if (from == to) return "";
  int e = move_new(from, to);
  struct stat a, b;
  // "Readme" -> "README" on a disk that ignores case.
  if (e == EEXIST && !lstat(from.c_str(), &a) && !lstat(to.c_str(), &b) && a.st_dev == b.st_dev &&
      a.st_ino == b.st_ino && a.st_nlink == 1 && !strcasecmp(from.c_str(), to.c_str()))
    e = rename(from.c_str(), to.c_str()) ? errno : 0;
  if (e == EEXIST) return "\"" + base(to) + "\" already exists.";
  return e ? why(e) : "";
}

string make_folder(const string &path) {
  if (!mkdir(path.c_str(), 0777)) return "";
  return errno == EEXIST ? "\"" + base(path) + "\" already exists." : why(errno);
}

// ---------------------------------------------------------------- Job

Job::Job(Kind k, std::vector<string> i, string d) : kind(k), items(std::move(i)), dest(std::move(d)), gc_(g_cancellable_new()) {}
Job::Job(Undo u) : kind(UNDO), gc_(g_cancellable_new()), todo_(std::move(u)) {}
Job::~Job() { g_object_unref(gc_); }

static std::mutex turn_mu;
static std::condition_variable turn_cv;
static bool turn_taken = false;

void Job::cancel() {
  { std::lock_guard<std::mutex> l(mu_); cancel_ = true; }
  g_cancellable_cancel(gc_);
  cv_.notify_all();
  turn_cv.notify_all();
}

void Job::pause(bool on) {
  { std::lock_guard<std::mutex> l(mu_); paused_ = on; }
  cv_.notify_all();
}

bool Job::go_on() {
  std::unique_lock<std::mutex> l(mu_);
  cv_.wait(l, [&] { return cancel_ || !paused_; });
  return !cancel_;
}

void Job::take_turn() {
  if (have_turn_) return;
  std::unique_lock<std::mutex> l(turn_mu);
  waiting = turn_taken;
  while (turn_taken && !cancel_) turn_cv.wait_for(l, std::chrono::milliseconds(200));
  waiting = false;
  if (!cancel_) turn_taken = have_turn_ = true;
}

string Job::current() { std::lock_guard<std::mutex> l(mu_); return current_; }
void Job::set_current(const string &p) { std::lock_guard<std::mutex> l(mu_); current_ = p; }

bool Job::fail(const string &path, const string &msg) {
  if (cancel_) return false;
  if (!skip_fails_) {
    bool all = false;
    Fail f = on_fail ? on_fail(path, msg, all) : Fail::SKIP;
    if (f == Fail::RETRY) return true;
    if (f == Fail::CANCEL) cancel();
    else if (all) skip_fails_ = true;
  }
  errors_ = true;
  return false;
}
bool Job::fail_errno(const string &path) { return fail(path, why(errno)); }

Clash Job::ask(const ClashInfo &c) {
  if (c.merge && all_merge_) return merge_answer_;
  if (!c.merge && all_file_ && (c.can_replace || file_answer_ != Clash::REPLACE)) return file_answer_;
  bool all = false;
  Clash a = on_clash ? on_clash(c, all) : Clash::SKIP;
  if (a == Clash::REPLACE && !c.can_replace) a = Clash::SKIP;
  if (a == Clash::CANCEL) cancel();
  else if (all) {
    (c.merge ? all_merge_ : all_file_) = true;
    (c.merge ? merge_answer_ : file_answer_) = a;
  }
  return a;
}

void Job::scan(const string &path) {
  struct stat s;
  if (cancel_ || lstat(path.c_str(), &s)) return;
  if (S_ISREG(s.st_mode)) total += s.st_size;
  if (!S_ISDIR(s.st_mode)) return;
  std::vector<string> names;
  list(path, names);
  for (auto &n : names) scan(join(path, n));
}

void Job::progress(int64_t cur, int64_t, void *self) {
  Job *j = (Job *)self;
  j->done = j->file_base_ + cur;
  j->go_on();  // pausing holds the copy here; cancelling is seen by GIO
}

// Copies one file, link or the like. 0, or an errno-like code with a reason.
int Job::copy_file(const string &src, const string &dst, bool replace, string &reason) {
  static std::atomic<unsigned> serial{0};
  string part;
  do part = join(dir_of(dst), ".spacefl-" + std::to_string(getpid()) + "-" + std::to_string(++serial) + ".part");
  while (exists(part));
  GFile *a = g_file_new_for_path(src.c_str()), *b = g_file_new_for_path(part.c_str());
  GError *e = nullptr;
  file_base_ = done;
  bool ok = g_file_copy(a, b, (GFileCopyFlags)(G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_ALL_METADATA), gc_, progress, this, &e);
  g_object_unref(a);
  g_object_unref(b);
  int code = 0;
  if (!ok) {
    code = EIO;
    reason = e ? e->message : "Unknown error";
  } else {
    code = replace ? (rename(part.c_str(), dst.c_str()) ? errno : 0) : move_new(part, dst);
    if (code) reason = why(code);
  }
  if (e) g_error_free(e);
  if (code) { unlink(part.c_str()); done = file_base_; }
  return code;
}

// dst does not exist. True if all of it was copied.
bool Job::copy_tree(const string &src, const string &dst) {
  for (;;) {
    if (!go_on()) return false;
    set_current(src);
    struct stat s;
    if (lstat(src.c_str(), &s)) { if (fail_errno(src)) continue; return false; }
    if (!S_ISDIR(s.st_mode)) {
      string reason;
      int code = copy_file(src, dst, false, reason);
      if (!code) {
        copied_.push_back({src, s});
        if (S_ISREG(s.st_mode)) done = file_base_ + s.st_size;
        count++;
        return true;
      }
      if (cancel_) return false;
      if (fail(src, reason)) continue;
      return false;
    }
    if (mkdir(dst.c_str(), 0700)) { if (fail_errno(dst)) continue; return false; }
    break;
  }
  std::vector<string> names;
  bool ok = true;
  while (names.clear(), !list(src, names))
    if (!fail_errno(src)) { ok = false; names.clear(); break; }
  for (auto &n : names) {
    if (cancel_) { ok = false; break; }
    if (!copy_tree(join(src, n), join(dst, n))) ok = false;
  }
  // Permissions and dates last: adding files changes the date, and a
  // read-only folder could not be filled.
  GFile *a = g_file_new_for_path(src.c_str()), *b = g_file_new_for_path(dst.c_str());
  g_file_copy_attributes(a, b, (GFileCopyFlags)(G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_ALL_METADATA), nullptr, nullptr);
  g_object_unref(a);
  g_object_unref(b);
  struct stat s;
  if (!lstat(src.c_str(), &s)) {
    if (chmod(dst.c_str(), s.st_mode & 07777)) {}
    timespec t[2] = {s.st_atim, s.st_mtim};
    utimensat(AT_FDCWD, dst.c_str(), t, AT_SYMLINK_NOFOLLOW);
    copied_.push_back({src, s});  // after its contents: removal goes in this order
  }
  return ok;
}

// After a complete copy to another disk.
void Job::remove_originals() {
  for (auto &c : copied_) {
    for (;;) {
      struct stat s;
      if (lstat(c.path.c_str(), &s)) break;
      if (S_ISDIR(c.st.st_mode)) {
        // Not empty means something new appeared in it: leave that alone.
        if (!rmdir(c.path.c_str()) || errno == ENOTEMPTY || errno == EEXIST) break;
      } else {
        bool same = s.st_ino == c.st.st_ino && s.st_size == c.st.st_size &&
                    s.st_mtim.tv_sec == c.st.st_mtim.tv_sec && s.st_mtim.tv_nsec == c.st.st_mtim.tv_nsec;
        if (!same) { fail(c.path, "It changed while being moved, so the original was kept."); break; }
        if (!unlink(c.path.c_str())) break;
      }
      if (!fail(c.path, "It was copied, but the original can't be removed: " + why(errno))) break;
    }
  }
}

void Job::merge(const string &src, const string &dst, bool move) {
  std::vector<string> names;
  while (names.clear(), !list(src, names))
    if (!fail_errno(src)) return;
  for (auto &n : names) {
    if (!go_on()) return;
    transfer(join(src, n), join(dst, n), move, false);
  }
  if (move && !cancel_) rmdir(src.c_str());  // stays if something was skipped
}

void Job::transfer(const string &src, string dst, bool move, bool top) {
  auto record = [&](bool as_move) {
    if (as_move) undo.moved.push_back({src, dst});
    else undo.created.push_back(dst);
    if (top) results.push_back(dst);
  };
  for (;;) {
    if (!go_on()) return;
    set_current(src);
    struct stat s, d;
    if (lstat(src.c_str(), &s)) { if (fail_errno(src)) continue; return; }
    bool dir = S_ISDIR(s.st_mode), replace = false;
    if (dir) {
      string rs = real(src), rd = real(dir_of(dst));
      if (!rs.empty() && (rd == rs || rd.compare(0, rs.size() + 1, rs + "/") == 0)) {
        if (move || dst != src) { fail(src, "A folder can't be put inside itself."); return; }
      }
    }
    if (!lstat(dst.c_str(), &d)) {
      if (s.st_dev == d.st_dev && s.st_ino == d.st_ino) {
        if (move) {
          if (real(dir_of(src)) != real(dir_of(dst)) || base(src) != base(dst))
            fail(src, "The source and the destination are the same file.");
          return;  // already there
        }
        dst = free_name(dst, dir);
        continue;
      }
      ClashInfo c;
      c.src = src; c.dst = dst;
      c.merge = dir && S_ISDIR(d.st_mode);
      c.can_replace = c.merge || (!dir && !S_ISDIR(d.st_mode));
      c.src_size = s.st_size; c.dst_size = d.st_size;
      c.src_time = s.st_mtime; c.dst_time = d.st_mtime;
      switch (ask(c)) {
        case Clash::CANCEL: return;
        case Clash::SKIP: if (S_ISREG(s.st_mode) && total > 0) total -= std::min<int64_t>(total, s.st_size); return;
        case Clash::KEEP_BOTH: dst = free_name(dst, dir); continue;
        case Clash::REPLACE:
          if (c.merge) { merge(src, dst, move); if (top) results.push_back(dst); return; }
          replace = true;
      }
    }
    // On the same disk, moving is only a rename.
    if (move) {
      int e = replace ? (rename(src.c_str(), dst.c_str()) ? errno : 0) : move_new(src, dst);
      if (!e) {
        count++;
        if (replace) { undo.replaced++; if (top) results.push_back(dst); } else record(true);
        return;
      }
      if (e == EEXIST) continue;  // it appeared just now: ask
      if (e != EXDEV) { if (fail(src, why(e))) continue; return; }
    }
    take_turn();
    if (cancel_) return;
    copied_.clear();
    errors_ = false;
    bool ok;
    if (replace) {
      string reason;
      int e = copy_file(src, dst, true, reason);
      if (e) { if (!cancel_ && fail(src, reason)) continue; return; }
      if (S_ISREG(s.st_mode)) done = file_base_ + s.st_size;
      count++;
      copied_.push_back({src, s});
      undo.replaced++;
      if (top) results.push_back(dst);
      ok = true;
    } else {
      if (dir && exists(dst)) continue;
      ok = copy_tree(src, dst);
      if (!exists(dst)) return;
    }
    if (!move) { if (!replace) record(false); return; }
    if (ok && !errors_ && !cancel_) {
      // Reach the disk before the only other copy goes away.
      int fd = open(dir_of(dst).c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
      bool synced = fd >= 0 && !syncfs(fd);
      int e = errno;
      if (fd >= 0) close(fd);
      if (synced) {
        remove_originals();
        // A complete move can be moved back; otherwise the copy is just a copy.
        if (!replace) record(!exists(src));
        return;
      }
      fail(dst, "It was copied, but writing to the disk failed, so the original was kept: " + why(e));
    }
    if (!replace) record(false);
    return;
  }
}

// ---------------------------------------------------------------- deleting

static bool delete_at(int dir, const char *name, dev_t dev, const string &path, string &bad, int &err,
                      const std::atomic<bool> &cancel, std::atomic<int> &count) {
  auto broke = [&](int e) { if (!err) { err = e; bad = path; } return false; };
  if (cancel) return false;
  struct stat s;
  if (fstatat(dir, name, &s, AT_SYMLINK_NOFOLLOW)) return errno == ENOENT || broke(errno);
  if (!S_ISDIR(s.st_mode)) {
    if (unlinkat(dir, name, 0) && errno != ENOENT) return broke(errno);
    count++;
    return true;
  }
  if (s.st_dev != dev) return broke(EBUSY);  // another disk is mounted here
  int fd = openat(dir, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0) return broke(errno);
  DIR *d = fdopendir(fd);
  if (!d) { int e = errno; close(fd); return broke(e); }
  std::vector<string> names;
  while (dirent *e = readdir(d))
    if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) names.push_back(e->d_name);
  bool ok = true;
  for (auto &n : names) ok = delete_at(dirfd(d), n.c_str(), dev, join(path, n), bad, err, cancel, count) && ok;
  closedir(d);
  if (!ok) return false;
  if (unlinkat(dir, name, AT_REMOVEDIR) && errno != ENOENT) return broke(errno);
  return true;
}

void Job::remove_tree(const string &path) {
  for (;;) {
    if (!go_on()) return;
    set_current(path);
    struct stat s;
    if (lstat(path.c_str(), &s)) { if (fail_errno(path)) continue; return; }
    string bad;
    int err = 0;
    if (delete_at(AT_FDCWD, path.c_str(), s.st_dev, path, bad, err, cancel_, count) || cancel_) return;
    if (!fail(bad, err == EBUSY ? "Another disk is mounted here." : why(err))) return;
  }
}

// ---------------------------------------------------------------- trash

// GIO does not say where a file went, so look for its .trashinfo.
static bool find_trashed(const string &orig, dev_t dev, Trashed &out) {
  struct Dir { string trash, top; };
  std::vector<Dir> dirs = {{string(g_get_user_data_dir()) + "/Trash", ""}};
  string top = dir_of(orig);
  struct stat s;
  while (top != "/" && !stat(dir_of(top).c_str(), &s) && s.st_dev == dev) top = dir_of(top);
  string uid = std::to_string(getuid());
  dirs.push_back({join(top, ".Trash/" + uid), top});
  dirs.push_back({join(top, ".Trash-" + uid), top});
  timespec best{0, 0};
  bool found = false;
  for (auto &d : dirs) {
    std::vector<string> names;
    list(d.trash + "/info", names);
    for (auto &n : names) {
      if (n.size() < 11 || n.compare(n.size() - 10, 10, ".trashinfo")) continue;
      string info = d.trash + "/info/" + n, file = d.trash + "/files/" + n.substr(0, n.size() - 10);
      if (stat(info.c_str(), &s) || !exists(file)) continue;
      if (found && (s.st_mtim.tv_sec < best.tv_sec || (s.st_mtim.tv_sec == best.tv_sec && s.st_mtim.tv_nsec <= best.tv_nsec))) continue;
      std::ifstream in(info);
      for (string line; std::getline(in, line);) {
        if (line.compare(0, 5, "Path=")) continue;
        string p = take(g_uri_unescape_string(line.c_str() + 5, nullptr));
        if (!p.empty() && p[0] != '/' && !d.top.empty()) p = join(d.top, p);
        if (p == orig) { found = true; best = s.st_mtim; out = {orig, file, info}; }
        break;
      }
    }
  }
  return found;
}

void Job::trash(const string &path, bool record) {
  for (;;) {
    if (!go_on()) return;
    set_current(path);
    struct stat s;
    if (lstat(path.c_str(), &s)) { if (fail_errno(path)) continue; return; }
    GFile *f = g_file_new_for_path(path.c_str());
    GError *e = nullptr;
    bool ok = g_file_trash(f, gc_, &e);
    g_object_unref(f);
    if (ok) {
      count++;
      Trashed t;
      if (record && find_trashed(path, s.st_dev, t)) undo.trashed.push_back(t);
      return;
    }
    string msg = e->message;
    if (e->code == G_IO_ERROR_NOT_SUPPORTED) msg = "There is no trash on this disk. Shift+Delete removes files for good.";
    g_error_free(e);
    if (!fail(path, msg)) return;
  }
}

void Job::run_undo() {
  auto each = [&](auto &v, auto fn) { for (auto it = v.rbegin(); it != v.rend() && go_on(); ++it) fn(*it); };
  each(todo_.trashed, [&](Trashed &t) {
    transfer(t.file, t.orig, true, true);
    if (!exists(t.file)) unlink(t.info.c_str());
  });
  each(todo_.moved, [&](std::pair<string, string> &m) { transfer(m.second, m.first, true, true); });
  each(todo_.created, [&](string &p) { if (exists(p)) trash(p, false); });
  each(todo_.folders, [&](string &p) {
    while (rmdir(p.c_str()) && errno != ENOENT) if (!fail(p, errno == ENOTEMPTY ? "The folder is not empty any more." : why(errno))) break;
  });
}

void Job::run() {
  if (kind == COPY || kind == MOVE) {
    struct stat s, d;
    bool have = !stat(dest.c_str(), &d);
    for (auto &i : items)
      if (kind == COPY || (have && !lstat(i.c_str(), &s) && s.st_dev != d.st_dev)) scan(i);
  }
  switch (kind) {
    case COPY:
    case MOVE: for (auto &i : items) { if (cancel_) break; transfer(i, join(dest, base(i)), kind == MOVE, true); } break;
    case TRASH: for (auto &i : items) { if (cancel_) break; trash(i, true); } break;
    case DELETE: for (auto &i : items) { if (cancel_) break; remove_tree(i); } break;
    case UNDO: run_undo(); undo = {}; break;
  }
  if (have_turn_) {
    { std::lock_guard<std::mutex> l(turn_mu); turn_taken = false; }
    have_turn_ = false;
    turn_cv.notify_all();
  }
}

}  // namespace ops
