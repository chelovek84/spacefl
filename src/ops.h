// ops.h - copy, move, trash, delete, undo. No widgets: runs on a worker thread.
//
// Rules this file keeps:
//  - A copy is written to a hidden ".spacefl-*.part" file and renamed when complete.
//  - Nothing is overwritten unless on_clash said REPLACE.
//  - Moving to another disk removes originals only after all of the item was
//    copied without errors, and only files that did not change meanwhile.
//  - Symbolic links are never followed.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <vector>

typedef struct _GCancellable GCancellable;

namespace ops {

enum Kind { COPY, MOVE, TRASH, DELETE, UNDO };
enum class Clash { REPLACE, SKIP, KEEP_BOTH, CANCEL };  // REPLACE merges two folders
enum class Fail { RETRY, SKIP, CANCEL };

struct ClashInfo {
  std::string src, dst;
  bool merge = false;        // both are folders
  bool can_replace = true;   // false: a file against a folder
  int64_t src_size = 0, dst_size = 0, src_time = 0, dst_time = 0;
};

struct Trashed { std::string orig, file, info; };

// What was done, so that it can be undone. Replaced files are not in here.
struct Undo {
  std::string label;
  std::vector<std::pair<std::string, std::string>> moved;  // from, to
  std::vector<std::string> created;                         // undo: to the trash
  std::vector<std::string> folders;                         // undo: rmdir, if still empty
  std::vector<Trashed> trashed;
  int replaced = 0;
  bool empty() const { return moved.empty() && created.empty() && folders.empty() && trashed.empty(); }
};

class Job {
 public:
  Job(Kind k, std::vector<std::string> items, std::string dest = "");
  explicit Job(Undo u);
  ~Job();
  Job(const Job &) = delete;

  const Kind kind;
  const std::vector<std::string> items;  // absolute paths
  const std::string dest;                // folder, for COPY and MOVE

  // Called on the worker thread; they block until the user has answered.
  // Set `all` to give the same answer to later questions of this kind.
  std::function<Clash(const ClashInfo &, bool &all)> on_clash;
  std::function<Fail(const std::string &path, const std::string &why, bool &all)> on_fail;

  void run();
  void cancel();
  void pause(bool on);
  bool cancelled() const { return cancel_; }
  bool paused() const { return paused_; }

  std::atomic<int64_t> total{0}, done{0};  // bytes
  std::atomic<int> count{0};               // files finished
  std::atomic<bool> waiting{false};        // for another copy to finish
  std::string current();

  // Valid after run():
  Undo undo;
  std::vector<std::string> results;  // new top-level paths in dest

 private:
  struct Copied { std::string path; struct stat st; };
  std::atomic<bool> cancel_{false}, paused_{false};
  std::mutex mu_;
  std::condition_variable cv_;
  std::string current_;
  GCancellable *gc_;
  Undo todo_;
  bool have_turn_ = false;
  bool all_file_ = false, all_merge_ = false, skip_fails_ = false;
  Clash file_answer_ = Clash::SKIP, merge_answer_ = Clash::SKIP;
  bool errors_ = false;             // something in the current item failed
  std::vector<Copied> copied_;      // of the current item

  void set_current(const std::string &p);
  bool go_on();                     // waits while paused; false when cancelled
  void take_turn();                 // one bulk copy at a time
  bool fail(const std::string &path, const std::string &why);  // true = retry
  bool fail_errno(const std::string &path) ;
  Clash ask(const ClashInfo &c);
  void scan(const std::string &path);
  void transfer(const std::string &src, std::string dst, bool move, bool top);
  void merge(const std::string &src, const std::string &dst, bool move);
  bool copy_tree(const std::string &src, const std::string &dst);
  int copy_file(const std::string &src, const std::string &dst, bool replace, std::string &why);
  void remove_originals();
  void remove_tree(const std::string &path);
  void trash(const std::string &path, bool record);
  void run_undo();
  static void progress(int64_t cur, int64_t total, void *self);
  int64_t file_base_ = 0;
};

std::string rename_item(const std::string &from, const std::string &to);  // error or ""
std::string make_folder(const std::string &path);
bool exists(const std::string &p);                     // also true for broken links
std::string free_name(const std::string &path, bool folder);  // "a (copy 2).txt"

}  // namespace ops
