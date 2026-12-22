#!/usr/bin/env bash
# Cross-compile SQLiteEditor.dll from WSL Ubuntu.  ARCH=i686 ./build.sh for 32-bit
set -euo pipefail
cd "$(dirname "$0")"

ARCH="${ARCH:-x86_64}"
CC="$ARCH-w64-mingw32-gcc"
CXX="$ARCH-w64-mingw32-g++"
SQLITE_ZIP="sqlite-amalgamation-3450300"
SQLITE_YEAR="2024"

if [ ! -f sqlite3.c ]; then
  echo "== downloading SQLite amalgamation"
  wget -q "https://www.sqlite.org/$SQLITE_YEAR/$SQLITE_ZIP.zip" -O sqlite.zip
  unzip -q -o sqlite.zip
  cp "$SQLITE_ZIP/sqlite3.c" "$SQLITE_ZIP/sqlite3.h" .
fi

OBJ="sqlite3.$ARCH.o"
if [ ! -f "$OBJ" ]; then
  echo "== compiling SQLite ($ARCH)"
  $CC -O2 -c sqlite3.c -o "$OBJ" \
    -DSQLITE_THREADSAFE=1 -DSQLITE_OMIT_LOAD_EXTENSION \
    -DSQLITE_ENABLE_FTS5 -DSQLITE_ENABLE_RTREE -DSQLITE_ENABLE_MATH_FUNCTIONS \
    -DSQLITE_ENABLE_DBSTAT_VTAB
fi

echo "== compiling plugin ($ARCH)"
$CXX -std=c++17 -O2 -s -shared -o SQLiteEditor.dll SQLiteEditor.cpp "$OBJ" \
  -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0601 -DWINVER=0x0601 \
  -static -static-libgcc -static-libstdc++ \
  -lcomctl32 -lcomdlg32 -lgdi32 -luser32

ls -l SQLiteEditor.dll
$ARCH-w64-mingw32-objdump -p SQLiteEditor.dll | grep "DLL Name" || true

