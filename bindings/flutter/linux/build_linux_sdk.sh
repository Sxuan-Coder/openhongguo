#!/bin/sh
# 从 pin 住的 SDK 源码构建 Linux x64 共享库。
#
# 用法：
#   build_linux_sdk.sh <sdk-root> <build-dir> <output-so>
#
# 约束：
#   - 只读 SDK 源码：先把需要的 Go 包复制到 <build-dir>/src 再编译；
#   - 不联网：GOPROXY=off、GOSUMDB=off、GOTOOLCHAIN=local；
#   - 模块只读：GOFLAGS=-mod=readonly；
#   - build-dir 与输出都不得位于 sdk-root 内。
set -eu

fail() {
  echo "openhongguo Linux SDK build: $*" >&2
  exit 1
}

[ "$#" -eq 3 ] || fail "usage: build_linux_sdk.sh <sdk-root> <build-dir> <output-so>"

SDK_ROOT=$(CDPATH= cd -- "$1" && pwd) || fail "cannot enter SDK root: $1"
BUILD_DIR=$2
OUTPUT=$3

case "$BUILD_DIR" in
  /*) ;;
  *) fail "build dir must be absolute: $BUILD_DIR" ;;
esac
case "$OUTPUT" in
  /*) ;;
  *) fail "output must be absolute: $OUTPUT" ;;
esac
case "$BUILD_DIR" in
  "$SDK_ROOT"|"$SDK_ROOT"/*) fail "build dir must be outside the SDK source: $BUILD_DIR" ;;
esac
case "$OUTPUT" in
  "$SDK_ROOT"/*) fail "output must be outside the SDK source: $OUTPUT" ;;
esac

[ "$(uname -s)" = "Linux" ] || fail "only Linux is supported (found $(uname -s))"
case "$(uname -m)" in
  x86_64|amd64) ;;
  *) fail "only x86_64 is supported (found $(uname -m))" ;;
esac
[ -f "$SDK_ROOT/go.mod" ] || fail "missing go.mod under $SDK_ROOT"
[ -f "$SDK_ROOT/bindings/windowspoc/main.go" ] || fail \
  "missing bindings/windowspoc/main.go under $SDK_ROOT"

GO=${GO:-go}
if [ ! -x "$GO" ] && ! command -v "$GO" >/dev/null 2>&1; then
  fail "Go toolchain not found (GO=$GO); install Go >= 1.22 or set GO=/path/to/go"
fi

CC=${CC:-}
cc_ok=0
if [ -n "$CC" ] && { [ -x "$CC" ] || command -v "$CC" >/dev/null 2>&1; }; then
  cc_ok=1
fi
if [ "$cc_ok" -eq 0 ]; then
  CC=""
  for candidate in cc gcc clang; do
    if command -v "$candidate" >/dev/null 2>&1; then
      CC=$candidate
      break
    fi
  done
fi
[ -n "$CC" ] || fail "C compiler not found for cgo; install gcc/clang or set CC=/path/to/cc"
if [ ! -x "$CC" ] && ! command -v "$CC" >/dev/null 2>&1; then
  fail "C compiler not executable: $CC"
fi

if [ -e "$BUILD_DIR" ]; then
  chmod -R u+w "$BUILD_DIR" 2>/dev/null || true
fi
rm -rf "$BUILD_DIR"
mkdir -p "$BUILD_DIR/src" "$BUILD_DIR/gocache" "$BUILD_DIR/gomodcache" \
  "$BUILD_DIR/gopath" "$BUILD_DIR/tmp"
mkdir -p "$(dirname -- "$OUTPUT")"
OUT_DIR=$(dirname -- "$OUTPUT")
OUT_TMP="$OUT_DIR/.$(basename -- "$OUTPUT").tmp.$$"
OUT_TMP_HEADER="${OUT_TMP%.*}.h"
cleanup() {
  rm -f "$OUT_TMP" "$OUT_TMP_HEADER" "$OUT_TMP".*
}
trap cleanup EXIT HUP INT TERM

SRC="$BUILD_DIR/src"
cp -a "$SDK_ROOT/go.mod" "$SRC/"
if [ -f "$SDK_ROOT/go.sum" ]; then
  cp -a "$SDK_ROOT/go.sum" "$SRC/"
fi
for package in sdk adapters internal; do
  cp -a "$SDK_ROOT/$package" "$SRC/"
done
mkdir -p "$SRC/bindings"
cp -a "$SDK_ROOT/bindings/internal" "$SRC/bindings/"
cp -a "$SDK_ROOT/bindings/windowspoc" "$SRC/bindings/"
# 源目录可能是只读的（Pub cache），复制后放开属主写权限，便于下次清理。
chmod -R u+w "$SRC"

export CC
export CGO_ENABLED=1
export GO111MODULE=on
export GOTOOLCHAIN=local
export GOPROXY=off
export GOSUMDB=off
export GOFLAGS=-mod=readonly
export GOCACHE="$BUILD_DIR/gocache"
export GOMODCACHE="$BUILD_DIR/gomodcache"
export GOPATH="$BUILD_DIR/gopath"
export GOTMPDIR="$BUILD_DIR/tmp"

cd "$SRC/bindings/windowspoc"
"$GO" build -buildmode=c-shared -buildvcs=false -trimpath \
  -ldflags="-s -w" -o "$OUT_TMP" .

[ -f "$OUT_TMP" ] || fail "Go build did not produce $OUT_TMP"
# 同一输出目录内 rename，替换旧 .so 是原子的；失败时旧文件保持不变。
mv -f "$OUT_TMP" "$OUTPUT"
printf 'built %s with %s\n' "$OUTPUT" "$("$GO" version)"
if command -v sha256sum >/dev/null 2>&1; then
  sha256sum "$OUTPUT"
fi
