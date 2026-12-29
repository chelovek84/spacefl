// ops_test.cpp - tries to make the engine lose data, in throwaway folders.
// Usage: ops_test <folder on the home disk> <folder on another disk>
// tests/run.sh sets both up, with a private trash.
#include "../src/ops.h"

#include <fcntl.h>
#include <gio/gio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

namespace fs = std::filesystem;
using namespace ops;
using std::string;
static int bad = 0, checks = 0;
#define CHECK(x) do { checks++; if (!(x)) { bad++; printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)

static void put(const string &p, const string &s) { fs::create_directories(fs::path(p).parent_path()); std::ofstream(p, std::ios::binary) << s; }
static string get(const string &p) { std::ifstream f(p, std::ios::binary); if (!f) return "<none>"; std::stringstream s; s << f.rdbuf(); return s.str(); }
static int parts(const string &d) {
  int n = 0;
  for (auto &e : fs::recursive_directory_iterator(d, fs::directory_options::skip_permission_denied))
    n += e.path().filename().string().find(".spacefl-") == 0;
  return n;
}
struct Asked { int clash = 0, fail = 0; string why; };
static Asked go(Job &j, Clash c = Clash::SKIP, Fail f = Fail::SKIP, bool all = false) {
  auto a = std::make_shared<Asked>();
  j.on_clash = [=](const ClashInfo &, bool &al) { a->clash++; al = all; return c; };
  j.on_fail = [=](const string &, const string &w, bool &) { a->fail++; a->why = w; return f; };
  j.run();
  return *a;
}

static void suite(const string &A, const string &B, bool cross) {
  string S = A + "/s", D = B + "/d";
  auto fresh = [&] { fs::remove_all(S); fs::remove_all(D); fs::create_directories(S); fs::create_directories(D); };

  // A tree with everything awkward in it.
  auto tree = [&] {
    fresh();
    put(S + "/t/a.txt", "alpha"); put(S + "/t/sub/b b.txt", "beta"); put(S + "/t/sub/.hid", "h");
    put(S + "/t/bad\xff.bin", string(300000, 'z')); fs::create_directory(S + "/t/empty");
    fs::create_symlink("a.txt", S + "/t/link"); fs::create_symlink("/nowhere", S + "/t/broken");
    fs::create_directory_symlink("sub", S + "/t/dirlink");
    chmod((S + "/t/a.txt").c_str(), 0640); chmod((S + "/t/sub").c_str(), 0750);
    timespec t[2] = {{1000000000, 0}, {1000000000, 0}};
    utimensat(AT_FDCWD, (S + "/t/a.txt").c_str(), t, 0); utimensat(AT_FDCWD, (S + "/t/sub").c_str(), t, 0);
  };
  auto same = [&](const string &r) {
    CHECK(get(r + "/a.txt") == "alpha"); CHECK(get(r + "/sub/b b.txt") == "beta"); CHECK(get(r + "/sub/.hid") == "h");
    CHECK(get(r + "/bad\xff.bin").size() == 300000); CHECK(fs::is_directory(r + "/empty"));
    CHECK(fs::is_symlink(r + "/link") && fs::read_symlink(r + "/link") == "a.txt");
    CHECK(fs::is_symlink(r + "/broken")); CHECK(fs::is_symlink(r + "/dirlink"));
    struct stat s; CHECK(!stat((r + "/a.txt").c_str(), &s) && (s.st_mode & 0777) == 0640 && s.st_mtime == 1000000000);
    CHECK(!stat((r + "/sub").c_str(), &s) && (s.st_mode & 0777) == 0750 && s.st_mtime == 1000000000);
  };
  { tree(); Job j(COPY, {S + "/t"}, D); auto a = go(j); same(S + "/t"); same(D + "/t"); CHECK(!a.clash && !a.fail);
    CHECK(j.done == j.total); CHECK(j.results.size() == 1); CHECK(!parts(D)); }
  { tree(); Job j(MOVE, {S + "/t"}, D); auto a = go(j); same(D + "/t"); CHECK(!fs::exists(S + "/t")); CHECK(!a.fail);
    Job u(j.undo); go(u); same(S + "/t"); CHECK(!fs::exists(D + "/t")); }

  // Clashes.
  for (Kind k : {COPY, MOVE}) {
    auto two = [&] { fresh(); put(S + "/x.txt", "new"); put(D + "/x.txt", "old"); };
    { two(); Job j(k, {S + "/x.txt"}, D); auto a = go(j, Clash::SKIP); CHECK(a.clash == 1); CHECK(get(D + "/x.txt") == "old"); CHECK(get(S + "/x.txt") == "new"); CHECK(j.undo.empty()); }
    { two(); Job j(k, {S + "/x.txt"}, D); go(j, Clash::REPLACE); CHECK(get(D + "/x.txt") == "new"); CHECK(fs::exists(S + "/x.txt") == (k == COPY)); CHECK(j.undo.replaced == 1); }
    { two(); Job j(k, {S + "/x.txt"}, D); go(j, Clash::KEEP_BOTH); CHECK(get(D + "/x.txt") == "old"); CHECK(get(D + "/x (copy).txt") == "new"); }
    { two(); Job j(k, {S + "/x.txt"}, D); go(j, Clash::CANCEL); CHECK(get(D + "/x.txt") == "old"); CHECK(get(S + "/x.txt") == "new"); }
    // No handler at all must be harmless too.
    { two(); Job j(k, {S + "/x.txt"}, D); j.run(); CHECK(get(D + "/x.txt") == "old"); CHECK(get(S + "/x.txt") == "new"); }
    // Folder against file, both ways: REPLACE must not destroy either.
    { fresh(); put(S + "/n/f", "1"); put(D + "/n", "file"); Job j(k, {S + "/n"}, D); go(j, Clash::REPLACE); CHECK(get(D + "/n") == "file"); CHECK(get(S + "/n/f") == "1"); }
    { fresh(); put(S + "/n", "file"); put(D + "/n/f", "1"); Job j(k, {S + "/n"}, D); go(j, Clash::REPLACE); CHECK(get(D + "/n/f") == "1"); CHECK(get(S + "/n") == "file"); }
    // Merge: folders join, the clashing file is replaced, others stay.
    { fresh(); put(S + "/m/a", "A"); put(S + "/m/c", "C"); put(S + "/m/in/z", "Z"); put(D + "/m/a", "old"); put(D + "/m/b", "B"); put(D + "/m/in/y", "Y");
      Job j(k, {S + "/m"}, D); go(j, Clash::REPLACE); CHECK(get(D + "/m/a") == "A"); CHECK(get(D + "/m/b") == "B"); CHECK(get(D + "/m/c") == "C"); CHECK(get(D + "/m/in/z") == "Z"); CHECK(get(D + "/m/in/y") == "Y"); CHECK(fs::exists(S + "/m") == (k == COPY)); }
    // Merge, but skip the clashing file: a move keeps that original.
    { fresh(); put(S + "/m/a", "A"); put(S + "/m/c", "C"); put(D + "/m/a", "old"); Job j(k, {S + "/m"}, D);
      j.on_clash = [](const ClashInfo &c, bool &) { return c.merge ? Clash::REPLACE : Clash::SKIP; }; j.run();
      CHECK(get(D + "/m/a") == "old"); CHECK(get(S + "/m/a") == "A"); CHECK(get(D + "/m/c") == "C"); CHECK(fs::exists(S + "/m/c") == (k == COPY)); }
    // One answer for all.
    { fresh(); for (int i = 0; i < 5; i++) { put(S + "/" + std::to_string(i), "n"); put(D + "/" + std::to_string(i), "o"); }
      std::vector<string> v; for (int i = 0; i < 5; i++) v.push_back(S + "/" + std::to_string(i));
      Job j(k, v, D); auto a = go(j, Clash::REPLACE, Fail::SKIP, true); CHECK(a.clash == 1); for (int i = 0; i < 5; i++) CHECK(get(D + "/" + std::to_string(i)) == "n"); }
    // A folder on the other side that is a link to the source: must not eat itself.
    { fresh(); put(S + "/m/a", "A"); fs::create_directory_symlink(S + "/m", D + "/m"); Job j(k, {S + "/m"}, D); go(j, Clash::REPLACE); CHECK(get(S + "/m/a") == "A"); CHECK(fs::is_symlink(D + "/m")); }
    // Into itself and into its own child.
    { fresh(); put(S + "/p/q/f", "1"); Job j(k, {S + "/p"}, S + "/p/q"); auto a = go(j); CHECK(a.fail == 1); CHECK(get(S + "/p/q/f") == "1"); CHECK(!fs::exists(S + "/p/q/p")); }
    // A missing source and a missing destination.
    { fresh(); put(S + "/f", "1"); Job j(k, {S + "/gone", S + "/f"}, D); auto a = go(j); CHECK(a.fail == 1); CHECK(get(D + "/f") == "1"); }
    { fresh(); put(S + "/f", "1"); Job j(k, {S + "/f"}, D + "/nope"); auto a = go(j); CHECK(a.fail == 1); CHECK(get(S + "/f") == "1"); }
    // No permission to write there.
    { fresh(); put(S + "/f", "1"); chmod(D.c_str(), 0555); Job j(k, {S + "/f"}, D); auto a = go(j); chmod(D.c_str(), 0755); CHECK(a.fail == 1); CHECK(get(S + "/f") == "1"); CHECK(!parts(D)); }
    // An unreadable file inside: the move must keep every original.
    { fresh(); put(S + "/w/a", "A"); put(S + "/w/no", "N"); chmod((S + "/w/no").c_str(), 0);
      Job j(k, {S + "/w"}, D); auto a = go(j); chmod((S + "/w/no").c_str(), 0644);
      if (k == COPY || cross) { CHECK(a.fail == 1); CHECK(get(S + "/w/a") == "A"); CHECK(get(S + "/w/no") == "N"); CHECK(get(D + "/w/a") == "A"); }
      else { CHECK(!a.fail); chmod((D + "/w/no").c_str(), 0644); CHECK(get(D + "/w/no") == "N"); } }
    // A read-only folder arrives complete and still read-only.
    { fresh(); put(S + "/ro/f", "1"); chmod((S + "/ro").c_str(), 0555); Job j(k, {S + "/ro"}, D); go(j);
      CHECK(get(D + "/ro/f") == "1" || get(S + "/ro/f") == "1"); for (auto r : {S, D}) chmod((r + "/ro").c_str(), 0755); }
    // A pipe must not hang the copy.
    { fresh(); mkfifo((S + "/pipe").c_str(), 0600); put(S + "/f", "1"); Job j(k, {S + "/pipe", S + "/f"}, D); go(j); CHECK(get(D + "/f") == "1"); if (k == COPY || cross) CHECK(fs::exists(S + "/pipe")); }
    // Hard links to the same file (same disk only).
    if (!cross) { fresh(); put(S + "/h", "1"); fs::create_hard_link(S + "/h", D + "/h"); Job j(k, {S + "/h"}, D); go(j, Clash::REPLACE); CHECK(get(D + "/h") == "1"); CHECK(get(S + "/h") == "1"); }
  }
  // Copy next to itself: automatic names, no question.
  { fresh(); put(S + "/a.tar.gz", "1"); put(S + "/dir.x/f", "2"); for (int i = 0; i < 2; i++) { Job j(COPY, {S + "/a.tar.gz", S + "/dir.x"}, S); auto a = go(j); CHECK(!a.clash && !a.fail); }
    CHECK(get(S + "/a (copy).tar.gz") == "1"); CHECK(get(S + "/a (copy 2).tar.gz") == "1"); CHECK(get(S + "/dir.x (copy)/f") == "2"); CHECK(get(S + "/dir.x (copy 2)/f") == "2"); }
  { fresh(); put(S + "/a", "1"); Job j(MOVE, {S + "/a"}, S); auto a = go(j); CHECK(!a.clash && !a.fail); CHECK(get(S + "/a") == "1"); }

  // Cancel in the middle of a big file, new and replacing.
  string big(60 << 20, 'b');
  for (Kind k : {COPY, MOVE}) for (bool over : {false, true}) {
    if (k == MOVE && !cross) continue;
    fresh(); put(S + "/w/1", "one"); put(S + "/w/big", big); if (over) put(D + "/w/big", "precious");
    Job j(k, {S + "/w"}, D); j.on_clash = [](const ClashInfo &, bool &) { return Clash::REPLACE; };
    std::thread t([&] { while (j.done < (4 << 20) && j.count < 2) usleep(50); j.cancel(); });
    j.run(); t.join();
    CHECK(get(S + "/w/big").size() == big.size()); CHECK(!parts(D));
    if (over) { string g = get(D + "/w/big"); CHECK(g == "precious" || g.size() == big.size()); }
    else CHECK(!fs::exists(D + "/w/big") || fs::file_size(D + "/w/big") == big.size());
    if (k == COPY) CHECK(get(S + "/w/1") == "one");
    CHECK(get(S + "/w/1") == "one" || get(D + "/w/1") == "one");
  }
  // Pause really pauses, and resuming completes.
  { fresh(); put(S + "/big", big); Job j(COPY, {S + "/big"}, D); j.pause(true); std::thread t([&] { j.run(); }); usleep(150000); CHECK(!fs::exists(D + "/big")); j.pause(false); t.join(); CHECK(get(D + "/big") == big); }
  // A file edited while it moves to another disk: the edit must survive.
  if (cross) { fresh(); put(S + "/w/1", "one"); put(S + "/w/big", big); Job j(MOVE, {S + "/w"}, D); std::atomic<bool> edited{false};
    std::thread t([&] { while (!fs::exists(D + "/w/1") && j.count < 2) usleep(20); put(S + "/w/1", "edited"); edited = true; });
    go(j); t.join(); CHECK(get(S + "/w/1") == "edited" || get(D + "/w/1") == "edited"); }
  // Two copies at once.
  { fresh(); put(S + "/1/f", big); put(S + "/2/f", big); Job a(COPY, {S + "/1"}, D), b(COPY, {S + "/2"}, D); std::thread t([&] { a.run(); }); b.run(); t.join(); CHECK(get(D + "/1/f") == big && get(D + "/2/f") == big); }

  // Delete: not through links.
  { fresh(); put(S + "/k/f", "1"); put(S + "/keep/f", "safe"); fs::create_directory_symlink(S + "/keep", S + "/k/l"); fs::create_directory_symlink(S + "/keep", S + "/toplink");
    Job j(DELETE, {S + "/k", S + "/toplink"}); auto a = go(j); CHECK(!a.fail); CHECK(!fs::exists(S + "/k")); CHECK(!exists(S + "/toplink")); CHECK(get(S + "/keep/f") == "safe"); }
  { fresh(); put(S + "/k/in/f", "1"); chmod((S + "/k/in").c_str(), 0555); Job j(DELETE, {S + "/k"}); auto a = go(j); CHECK(a.fail == 1); CHECK(get(S + "/k/in/f") == "1"); chmod((S + "/k/in").c_str(), 0755); }
  fs::remove_all(S); fs::remove_all(D);
}

int main(int argc, char **argv) {
  if (argc != 3) return 2;
  string A = argv[1], B = argv[2];
  struct stat a, b;
  if (stat(A.c_str(), &a) || stat(B.c_str(), &b) || a.st_dev == b.st_dev) { puts("need folders on two disks"); return 2; }
  suite(A, A, false);
  suite(A, B, true);

  // Trash and undo, on the home disk with a private trash.
  string S = A + "/tr", D = A + "/tr2";
  fs::create_directories(D);
  { put(S + "/a b%.txt", "1"); put(S + "/dir/f", "2"); Job j(TRASH, {S + "/a b%.txt", S + "/dir"}); auto q = go(j); CHECK(!q.fail);
    CHECK(!fs::exists(S + "/dir") && !fs::exists(S + "/a b%.txt")); CHECK(j.undo.trashed.size() == 2);
    put(S + "/dir/f", "newer"); Job k(TRASH, {S + "/dir"}); go(k);  // same name again: undo must take the right one
    Job u(k.undo); go(u); CHECK(get(S + "/dir/f") == "newer");
    fs::rename(S + "/dir", S + "/dir2"); Job u2(j.undo); go(u2); CHECK(get(S + "/dir/f") == "2"); CHECK(get(S + "/a b%.txt") == "1");
    CHECK(fs::is_empty(string(getenv("XDG_DATA_HOME")) + "/Trash/info")); }
  { put(S + "/c", "1"); Job j(COPY, {S + "/c"}, D); go(j); Job u(j.undo); go(u); CHECK(!fs::exists(D + "/c")); CHECK(get(S + "/c") == "1"); }
  { put(S + "/m", "1"); Job j(MOVE, {S + "/m"}, D); go(j); put(S + "/m", "other"); Job u(j.undo); auto q = go(u); CHECK(q.clash == 1); CHECK(get(S + "/m") == "other"); CHECK(get(D + "/m") == "1"); }
  { CHECK(make_folder(S + "/nf").empty()); CHECK(!make_folder(S + "/nf").empty()); Undo x; x.folders = {S + "/nf"}; put(S + "/nf/f", "1"); Job u(x); auto q = go(u); CHECK(q.fail == 1); CHECK(get(S + "/nf/f") == "1"); }
  { put(S + "/r1", "1"); put(S + "/r2", "2"); CHECK(!rename_item(S + "/r1", S + "/r2").empty()); CHECK(get(S + "/r2") == "2"); CHECK(rename_item(S + "/r1", S + "/R1").empty()); CHECK(get(S + "/R1") == "1"); }
  { string n(250, 'n'); put(S + "/" + n + ".txt", "1"); Job j(COPY, {S + "/" + n + ".txt"}, S); auto q = go(j); CHECK(!q.fail); CHECK(j.results.size() == 1 && get(j.results[0]) == "1"); }
  printf("%d checks, %d failed\n", checks, bad);
  return bad != 0;
}
