#!/bin/sh
# Builds, for the host, libuci and the uci module of ucode from the sources of
# an OpenWrt build tree, so that the ucode scripts can be tested off the router.
#
#   host-ucode-uci.sh <openwrt tree> <output dir>
# then: LD_LIBRARY_PATH=<output dir> <tree>/staging_dir/hostpkg/bin/ucode -L <output dir> ...
set -e
TREE=$(cd "$1" && pwd)
OUT=$(mkdir -p "$2" && cd "$2" && pwd)
UCI=$(ls -d "$TREE"/build_dir/target-*/uci-*/ | head -1)
UCODE=$(ls -d "$TREE"/build_dir/hostpkg/ucode-*/ | head -1)
[ -d "$UCI" ] && [ -d "$UCODE" ] || {
	echo "needs the uci (target) and ucode (host) sources built in $TREE" >&2
	exit 1
}
[ -f "$OUT/uci.so" ] && [ -f "$OUT/libuci.so" ] && exit 0
cd "$UCI"
cc -shared -fPIC -O1 -o "$OUT/libuci.so" libuci.c file.c util.c delta.c parse.c blob.c \
	-I. -I"$TREE/staging_dir/host/include" -L"$TREE/staging_dir/host/lib" -lubox
cc -shared -fPIC -O1 -D_GNU_SOURCE -o "$OUT/uci.so" "$UCODE/lib/uci.c" -I"$UCODE/include" -I"$UCI" -I"$TREE/staging_dir/host/include" \
	-L"$OUT" -luci
