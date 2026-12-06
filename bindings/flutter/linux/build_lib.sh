#!/bin/sh
# 开发期独立构建入口：调用 build_linux_sdk.sh，把 .so 放到临时构建目录。
#
# 用法：
#   bindings/flutter/linux/build_lib.sh
#   GO=/path/to/go BUILD_DIR=/abs/build OUT=/abs/libopenhongguo.so \
#     bindings/flutter/linux/build_lib.sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
SDK_ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../../.." && pwd)

if [ -z "${BUILD_DIR:-}" ]; then
  BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/openhongguo-linux-sdk.XXXXXX")
fi
case "$BUILD_DIR" in
  /*) ;;
  *) BUILD_DIR="$(CDPATH= cd -- "$(dirname -- "$BUILD_DIR")" && pwd)/$(basename -- "$BUILD_DIR")" ;;
esac

OUT=${OUT:-$BUILD_DIR/libopenhongguo.so}
case "$OUT" in
  /*) ;;
  *) OUT="$(pwd)/$OUT" ;;
esac

exec sh "$SCRIPT_DIR/build_linux_sdk.sh" "$SDK_ROOT" "$BUILD_DIR" "$OUT"
