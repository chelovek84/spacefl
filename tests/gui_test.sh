#!/bin/sh
# Runs gui_test.py against the real program on a hidden display, inside a
# bubblewrap sandbox: the disk is read-only except for one throwaway folder,
# there is no network, and no application can be launched.
set -e
BIN=$(readlink -f "${1:-./spacefl}"); HERE=$(readlink -f "$(dirname "$0")")
for t in bwrap Xvfb xdotool import convert python3; do command -v $t >/dev/null || { echo "test-gui needs $t"; exit 2; }; done
BOX=$(mktemp -d "$HOME/.cache/spacefl-gui-XXXXXX")
trap 'chmod -R u+rwx "$BOX"; rm -rf "$BOX"' EXIT
mkdir -p "$BOX/data" "$BOX/cfg" "$BOX/run" "$BOX/share" "$BOX/w"
ln -s /usr/share/icons "$BOX/share/icons"; ln -s /usr/share/mime "$BOX/share/mime"
cp "$BIN" "$BOX/spacefl"; cp "$HERE/gui_test.py" "$BOX/"
bwrap --ro-bind / / --dev /dev --proc /proc --tmpfs /dev/shm --tmpfs /tmp --bind "$BOX" "$BOX" \
  --unshare-net --unshare-pid --unshare-ipc --die-with-parent --clearenv \
  --setenv PATH "$PATH" --setenv LD_LIBRARY_PATH "$LD_LIBRARY_PATH" --setenv LANG "${LANG:-C.UTF-8}" \
  --setenv HOME "$BOX" --setenv XDG_DATA_HOME "$BOX/data" --setenv XDG_CONFIG_HOME "$BOX/cfg" \
  --setenv XDG_RUNTIME_DIR "$BOX/run" --setenv XDG_DATA_DIRS "$BOX/share" --setenv GIO_USE_VFS local \
  --setenv DISPLAY :87 --setenv BOX "$BOX" python3 "$BOX/gui_test.py"
