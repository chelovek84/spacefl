#!/bin/sh
# Builds and runs the engine test in throwaway folders on two disks.
set -e
cd "$(dirname "$0")/.."
A=$(mktemp -d "$HOME/.cache/spacefl-test-XXXXXX"); B=$(mktemp -d "${SPACEFL_TEST_DISK2:-/dev/shm}/spacefl-test-XXXXXX")
trap 'chmod -R u+rwx "$A" "$B"; rm -rf "$A" "$B"' EXIT
mkdir -p "$A/work" "$A/home" "$A/data"
g++ -std=c++17 -g -O1 -Wall -Wextra $SAN $(pkg-config --cflags gio-2.0) -o "$A/ops_test" tests/ops_test.cpp src/ops.cpp $(pkg-config --libs gio-2.0) -pthread
HOME="$A/home" XDG_DATA_HOME="$A/data" GIO_USE_VFS=local timeout 100 "$A/ops_test" "$A/work" "$B"
