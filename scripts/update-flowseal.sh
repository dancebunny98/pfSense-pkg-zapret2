#!/bin/sh
# Download and compile the current Flowseal main branch for pfSense.
set -eu
BASE=/usr/local/etc/zapret2
CONVERTER=/usr/local/share/zapret2/convert.php
URL=https://github.com/Flowseal/zapret-discord-youtube/archive/refs/heads/main.tar.gz
TMP=$(mktemp -d /tmp/zapret2-flowseal.XXXXXX)
mkdir -p "$BASE"
STAGE=$(mktemp -d "$BASE/.flowseal-stage.XXXXXX")
PREVIOUS="$BASE/.flowseal-previous.$$"
trap 'rm -rf "$TMP" "$STAGE"' EXIT HUP INT TERM

curl -fLsS --connect-timeout 15 --max-time 180 "$URL" -o "$TMP/source.tar.gz"
mkdir "$TMP/unpack"
tar -xzf "$TMP/source.tar.gz" -C "$TMP/unpack"
SRC="$TMP/unpack/zapret-discord-youtube-main"
[ -d "$SRC/lists" ] && [ -d "$SRC/lua" ] && [ -d "$SRC/bin" ] || {
    echo 'Incomplete Flowseal archive' >&2; exit 1;
}
mkdir "$STAGE/lists" "$STAGE/lua" "$STAGE/bin"
cp "$SRC"/general*.bat "$STAGE/"
cp "$SRC/lists"/*.txt "$STAGE/lists/"
if [ -s "$SRC/.service/ipset-service.txt" ]; then
    cp "$SRC/.service/ipset-service.txt" "$STAGE/lists/ipset-all.txt"
fi
cp "$SRC/lua"/*.lua "$STAGE/lua/"
cp "$SRC/bin"/*.bin "$STAGE/bin/"
# The upstream user files are local state; preserve edited copies.
for name in ipset-exclude-user.txt list-exclude-user.txt list-general-user.txt; do
    if [ -f "$BASE/flowseal/lists/$name" ]; then
        cp "$BASE/flowseal/lists/$name" "$STAGE/lists/$name"
    fi
done
[ -f "$STAGE/lists/ipset-exclude-user.txt" ] || printf '203.0.113.113/32\n' > "$STAGE/lists/ipset-exclude-user.txt"
[ -f "$STAGE/lists/list-exclude-user.txt" ] || printf 'domain.example.abc\n' > "$STAGE/lists/list-exclude-user.txt"
[ -f "$STAGE/lists/list-general-user.txt" ] || printf 'domain.example.abc\n' > "$STAGE/lists/list-general-user.txt"
php "$CONVERTER" "$STAGE" "$STAGE/profiles.json"
[ -s "$STAGE/profiles.json" ] || exit 1
chmod -R a+rX "$STAGE"
if [ -d "$BASE/flowseal" ]; then
    mv "$BASE/flowseal" "$PREVIOUS"
fi
if ! mv "$STAGE" "$BASE/flowseal"; then
    [ ! -d "$PREVIOUS" ] || mv "$PREVIOUS" "$BASE/flowseal"
    exit 1
fi
rm -rf "$PREVIOUS"
echo 'Flowseal strategies, lists, Lua and fake files updated.'
