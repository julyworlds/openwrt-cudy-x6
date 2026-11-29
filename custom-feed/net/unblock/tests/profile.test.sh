#!/bin/sh
# Tests of the profile export and import (files/unblock.profile).
#
#   tests/profile.test.sh <openwrt tree>
# (builds libuci and the uci module of ucode for the host in tests/.host)
HERE=$(cd "$(dirname "$0")" && pwd)
TREE=$(cd "${1:?usage: $0 <openwrt tree>}" && pwd)
HOST="$HERE/.host"
"$HERE/host-ucode-uci.sh" "$TREE" "$HOST" || exit 1
UCODE="$TREE/staging_dir/hostpkg/bin/ucode"
export LD_LIBRARY_PATH="$HOST:$TREE/staging_dir/host/lib"
PROFILE="$HERE/../files/unblock.profile"

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
export UNBLOCK_CONFDIR="$WORK/config" UNBLOCK_SAVEDIR="$WORK/save"
mkdir -p "$UNBLOCK_CONFDIR" "$UNBLOCK_SAVEDIR"

fails=0 checks=0
ok() { checks=$((checks + 1)); }
bad() { checks=$((checks + 1)); fails=$((fails + 1)); echo "FAIL: $*" >&2; }
check() { # description, command...
	local what="$1"; shift
	if "$@"; then ok; else bad "$what"; fi
}

profile() { "$UCODE" -L "$HOST" -L "$TREE/staging_dir/hostpkg/lib/ucode" "$PROFILE" "$@"; }

# value of an option (lists joined with spaces), or "<none>"
get() {
	"$UCODE" -L "$HOST" -L "$TREE/staging_dir/hostpkg/lib/ucode" -e '
		import { cursor } from "uci";
		let c = cursor(getenv("UNBLOCK_CONFDIR"), getenv("UNBLOCK_SAVEDIR"));
		c.load("unblock");
		let v = c.get("unblock", ARGV[0], ARGV[1]);
		print(v == null ? "<none>" : (type(v) == "array" ? join(" ", v) : v), "\n");' -- "$1" "$2"
}

cat > "$UNBLOCK_CONFDIR/unblock" <<'CONF'
config globals 'globals'
	option enabled '1'

config exit 'vpn'
	option interface 'vpnNoInternet'

config source 'hayahora'
	option exit 'vpn'
	option url 'https://example.org/list.json'
	option interval '300'
	option check 'tls'

config detector 'cloudflare'
	option exit 'vpn'
	list range '104.16.0.0/13'
	list range '2606:4700::/32'
CONF
ORIGINAL=$(cat "$UNBLOCK_CONFDIR/unblock")

# export prints the configuration as it is
check "export prints the configuration" [ "$(profile export)" = "$ORIGINAL" ]

# importing what was exported changes nothing
profile export > "$WORK/exported"
check "import of an export succeeds" profile import "$WORK/exported" >/dev/null
check "import of an export keeps the values" [ "$(get cloudflare range)" = "104.16.0.0/13 2606:4700::/32" ]
check "import of an export keeps the exit" [ "$(get vpn interface)" = "vpnNoInternet" ]
FIRST=$(profile export)
profile import "$WORK/exported" >/dev/null
check "importing twice gives the same configuration" [ "$(profile export)" = "$FIRST" ]

# a profile adds its sections and replaces those with the same name, whole
cat > "$WORK/profile" <<'CONF'
config source 'hayahora'
	option exit 'vpn'
	option url 'https://example.org/other.json'
	option interval '600'

config static 'fixed'
	option exit 'vpn'
	list address '203.0.113.7'
	list address '203.0.113.0/30'
CONF
check "import of a profile succeeds" profile import "$WORK/profile" >/dev/null
check "same-named section replaced: new value" [ "$(get hayahora interval)" = "600" ]
check "same-named section replaced: option it lacks removed" [ "$(get hayahora check)" = "<none>" ]
check "new section added with its list" [ "$(get fixed address)" = "203.0.113.7 203.0.113.0/30" ]
check "other sections kept" [ "$(get cloudflare range)" = "104.16.0.0/13 2606:4700::/32" ]
check "globals kept" [ "$(get globals enabled)" = "1" ]

# what isn't an unblock profile is refused and changes nothing
BEFORE=$(profile export)
printf "config interface 'lan'\n\toption proto 'static'\n" > "$WORK/other"
check "foreign section type refused" sh -c '! "$0" "$@" 2>/dev/null' "$UCODE" -L "$HOST" -L "$TREE/staging_dir/hostpkg/lib/ucode" "$PROFILE" import "$WORK/other"
echo "not a configuration" > "$WORK/garbage"
check "garbage refused" sh -c '! "$0" "$@" 2>/dev/null' "$UCODE" -L "$HOST" -L "$TREE/staging_dir/hostpkg/lib/ucode" "$PROFILE" import "$WORK/garbage"
check "missing file refused" sh -c '! "$0" "$@" 2>/dev/null' "$UCODE" -L "$HOST" -L "$TREE/staging_dir/hostpkg/lib/ucode" "$PROFILE" import "$WORK/none"
check "refused imports change nothing" [ "$(profile export)" = "$BEFORE" ]
check "usage without arguments" sh -c '! "$0" "$@" 2>/dev/null' "$UCODE" "$PROFILE"

# no configuration: nothing to export
rm "$UNBLOCK_CONFDIR/unblock"
check "export without configuration fails" sh -c '! "$0" "$@" >/dev/null 2>&1' "$UCODE" -L "$HOST" -L "$TREE/staging_dir/hostpkg/lib/ucode" "$PROFILE" export
check "temporary directories removed" [ -z "$(ls -d /tmp/unblock-profile-* 2>/dev/null)" ]

echo "$checks checks, $fails failed"
[ "$fails" = 0 ]
