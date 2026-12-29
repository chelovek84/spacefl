# SpaceFL

**A calm, fast file manager for Linux with compact tabs and split view.**

SpaceFL is a small native program built with [FLTK](https://www.fltk.org/) 1.4 for the interface and GIO for the files. It looks good without any setup, has very few options, and takes care not to lose your data.

![SpaceFL with the light theme](docs/screenshots/light.png)

![The dark theme with the details view](docs/screenshots/details-dark.png)

## Features

- **Compact tabs.** Each tab is only as wide as its folder's name. Reorder them by dragging, close them with a middle click. Your tabs come back next time.
- **Split view.** Two folders side by side (F3), each side with its own tabs.
- **Compact list or details.** Columns of icons and names by default; Ctrl+D shows size, type and date, with headers you click to sort. The view is the same for every folder: there are no per-folder settings to get lost in.
- **Everyday file work.** Copy, move, rename, trash and delete, by keyboard, menu or drag and drop, with undo.
- **Progress you can control.** Longer jobs show their speed and time left in a strip at the bottom, with pause and cancel. The window never freezes.
- **Quick to move around.** Type a name to jump to it, Ctrl+L to type a path (Tab completes it), back and forward like a browser. Folders update by themselves when something changes.
- **Bookmarks and devices.** The sidebar shows the bookmarks you already have in GTK file managers, and your disks: click one to mount it.
- **Fits your desktop.** Uses your icon theme, font and font smoothing (read from the Xfce or GTK settings). Light and dark themes.

![Split view](docs/screenshots/split-light.png)

![The dark theme and the right-click menu](docs/screenshots/menu-dark.png)

## Careful with your files

- A copy is written under a temporary name and put in place only when it is complete. An interrupted copy never leaves half a file under the real name, or damages the file it was going to replace.
- Moving to another disk removes the originals only after everything was copied and written to the disk, and only files that didn't change in the meantime.
- Nothing is replaced without asking, and Enter never means "Replace".
- Symbolic links are never followed when copying or deleting.
- `make test` tries to make the engine lose data, in throwaway folders.

This is still a young program. Keep backups, as you should with any file manager.

## Requirements

A Linux system with FLTK 1.4. On Debian and Ubuntu releases that have the `libfltk1.4-dev` package:

```sh
sudo apt install build-essential pkg-config libfltk1.4-dev libglib2.0-dev libpango1.0-dev
```

## Build and install

```sh
make                        # builds ./spacefl
./spacefl                   # or: ./spacefl ~/some/folder
sudo make install           # /usr/local, with a menu entry and icon
make PREFIX=$HOME/.local install   # or just for you, no sudo
```

`make default` (without sudo) makes folders open with SpaceFL. `sudo make uninstall` removes it again.

## Keyboard

| Key | Action |
|---|---|
| Enter | open |
| letters | jump to a name |
| Ctrl+C / Ctrl+X / Ctrl+V | copy / cut / paste |
| Ctrl+Z | undo |
| F2 | rename |
| Delete / Shift+Delete | move to the trash / delete for good |
| Ctrl+Shift+N | new folder |
| Ctrl+A | select all |
| Ctrl+Shift+C | copy the path |
| F4 | open a terminal here |
| Ctrl+T / Ctrl+W | new tab / close tab |
| Ctrl+Tab, Alt+1 … Alt+9 | switch tabs |
| F3 | split view; Tab switches sides |
| Alt+Up | parent folder |
| Backspace, Alt+Left / Alt+Right | back / forward |
| Alt+Home | home folder |
| Ctrl+L | type a path |
| Ctrl+H / Ctrl+D | hidden files / details |
| F5 / F9 | reload / sidebar |
| Ctrl++ / Ctrl+- / Ctrl+0 | bigger / smaller / normal size |

**Drag and drop:** moves on the same disk and copies to another one. Hold Ctrl to copy, Shift to move. Files dropped from or on other programs are always copied.

## Limitations

- Cut and copied files can be pasted in SpaceFL windows only. Other programs get the paths as text; drag the files instead.
- Undo covers the last 20 actions, until the window closes. Replaced files and permanent deletes can't be undone.
- No thumbnails, search, archives or network places yet.
- It doesn't manage the desktop (icons, wallpaper), and won't.

## How it works

```
src/ops.cpp      copy, move, trash, delete, undo (no FLTK in here)
src/model.cpp    folders, sorting, places, devices, opening files
src/widgets.cpp  tabs, file view, sidebar, path field, themes
src/dialogs.cpp  questions and the progress strip
src/icons.cpp    icons and font of the desktop
src/textfix.cpp  makes FLTK's text as sharp as GTK's
src/main.cpp     window, menus, actions
tests/           engine tests, and a GUI test that runs in a sandbox
```

Folders are read and files are copied on worker threads. Settings are in `~/.config/spacefl/spacefl.prefs`.

## Testing

```sh
make test       # the copy/move engine, in throwaway folders on two disks
make test-gui   # clicks through the real program on a hidden display
```

`make test-gui` needs `bubblewrap`, `xvfb`, `xdotool`, `imagemagick` and `python3`. It runs in a sandbox where everything but one throwaway folder is read-only.

## Why the name

SpaceFL was inspired by [SpaceFM](https://ignorantguru.github.io/spacefm/), which is no longer developed. It is a new program: it shares no code with SpaceFM and isn't affiliated with it.

## License

[MIT](LICENSE) © 2026 chelovek84
