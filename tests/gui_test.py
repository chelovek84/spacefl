"""Drives the real program with keys and mouse, and checks the files on disk.

Run it through gui_test.sh only: it needs the sandbox made there.
"""
import os
import subprocess as sp
import time

BOX = os.environ["BOX"]
W = BOX + "/w"
F2, F3 = "68", "69"  # key codes: xdotool may add Alt to function key names
failed = 0


def x(*args):
    sp.run(["xdotool"] + [str(a) for a in args], stderr=sp.DEVNULL)


def key(*keys, wait=0.35):
    x("key", "--delay", "40", *keys)
    time.sleep(wait)


def write(text, wait=0.3):
    x("type", "--delay", "15", text)
    time.sleep(wait)


def select(name):
    """Type-ahead; then wait until it forgets the typed text."""
    key("Home")
    write(name, 1.7)


def other_tab():
    key("ctrl+Tab", wait=0.6)


def put(path, text):
    path = W + "/" + path
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def get(path):
    try:
        with open(W + "/" + path) as f:
            return f.read()
    except OSError:
        return None


def has(path):
    return os.path.lexists(W + "/" + path)


def check(what, good):
    global failed
    failed += not good
    print(("ok    " if good else "FAIL  ") + what, flush=True)


def ink(left, top, w, h):
    """Number of dark pixels in a part of the screen."""
    png = BOX + "/ink.png"
    sp.run(["import", "-window", "root", png])
    r = sp.run(["convert", png, "-crop", f"{w}x{h}+{left}+{top}", "+repage", "-colorspace", "gray", "-threshold", "50%",
                "-format", "%[fx:round((1-mean)*w*h)]", "info:"], capture_output=True, text=True)
    return int(float(r.stdout or 0))


sp.Popen(["Xvfb", os.environ["DISPLAY"], "-screen", "0", "1200x700x24", "-nolisten", "tcp"], stderr=sp.DEVNULL)
time.sleep(1.5)
if sp.run(["xdotool", "getmouselocation"], capture_output=True).returncode:
    raise SystemExit("The hidden display did not start.")

for name in "abcde":
    put(f"A/{name}.txt", name)
put("A/dir/in.txt", "in")
put("B/b.txt", "old b")
app = sp.Popen([BOX + "/spacefl", W + "/A", W + "/B"], stderr=sp.DEVNULL)
time.sleep(2.5)
x("mousemove", 800, 600)

# Clipboard and undo
select("a.txt"); key("ctrl+c"); other_tab(); key("ctrl+v", wait=1)
check("copy", get("B/a.txt") == "a" and get("A/a.txt") == "a")
other_tab(); select("c.txt"); key("ctrl+x"); other_tab(); key("ctrl+v", wait=1)
check("cut and paste", get("B/c.txt") == "c" and not has("A/c.txt"))
key("ctrl+z", wait=1)
check("undo a move", get("A/c.txt") == "c" and not has("B/c.txt"))

# A name that is taken: B/b.txt exists
other_tab(); select("b.txt"); key("ctrl+c"); other_tab()
key("ctrl+v", wait=1); key("Return", wait=0.8)
check("clash: Enter does not replace", get("B/b.txt") == "old b")
key("ctrl+v", wait=1); key("Escape", wait=0.6)
check("clash: Escape does not replace", get("B/b.txt") == "old b")
key("ctrl+v", wait=1); key("Tab", "Tab", "space", wait=0.8)
check("clash: Replace", get("B/b.txt") == "b")

# Rename, new folder
other_tab(); select("d.txt"); key(F2, wait=0.6); write("e"); key("Return", wait=0.5)
check("rename to a taken name is refused", get("A/d.txt") == "d" and get("A/e.txt") == "e")
key("ctrl+a"); write("new name.md"); key("Return", wait=0.8)
check("rename", get("A/new name.md") == "d")
key("ctrl+z", wait=1)
check("undo a rename", get("A/d.txt") == "d")
key("ctrl+shift+n", wait=0.6); key("ctrl+a"); write("made"); key("Return", wait=0.8)
check("new folder", os.path.isdir(W + "/A/made"))

# Trash and delete
select("e.txt"); key("Delete", wait=1.2)
check("trash", not has("A/e.txt"))
key("ctrl+z", wait=1.2)
check("undo trash", get("A/e.txt") == "e")
select("made"); key("shift+Delete", wait=0.6); key("Escape", wait=0.5)
check("delete: Escape keeps it", has("A/made"))
key("shift+Delete", wait=0.6); key("Return", wait=0.8)
check("delete", not has("A/made"))

# Typing a path
select("a.txt"); key("ctrl+l"); key("Delete", "shift+Delete", "ctrl+x", "ctrl+v", "ctrl+z", wait=0.6); key("Escape")
check("editing keys in the path field don't touch files", get("A/a.txt") == "a" and get("A/d.txt") == "d")
# FLTK repaints only the changed part of a field: the rest must stay visible.
key("ctrl+l"); key("ctrl+a"); write("/mmmm", 0.5)
before = ink(222, 32, 40, 26)
write("mmmmmmmm", 0.5)
after = ink(222, 32, 40, 26)
check(f"the typed path stays visible ({before}, {after})", before > 30 and abs(before - after) < 12)
key("Escape")

# Drag "a.txt" onto "dir"
x("mousemove", 217, 165, "mousedown", 1, "mousemove", 230, 175); time.sleep(0.2)
x("mousemove", 225, 150); time.sleep(0.2)
x("mousemove", 215, 130); time.sleep(0.3)
x("mouseup", 1); time.sleep(1.2)
check("drag into a folder", has("A/dir/a.txt") and not has("A/a.txt"))
key(F3, wait=1); key("ctrl+d", wait=0.5)
check("still running", app.poll() is None)
app.terminate()
print(f"{failed} failed")
raise SystemExit(failed != 0)
