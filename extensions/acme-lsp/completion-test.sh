#!/bin/sh
set -eu
here=$(CDPATH= cd -P "$(dirname "$0")" && pwd -P)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/p9p-completion.XXXXXX")
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
mkdir -p "$tmp/bin"
cp "$here/../../bin/Lassist" "$tmp/bin/"
/bin/sh -n "$tmp/bin/Lassist"
if PLAN9="$tmp" "$tmp/bin/Lassist" >/dev/null 2>&1; then
    echo 'missing L unexpectedly accepted' >&2
    exit 1
fi
cat > "$tmp/bin/L" <<'STUB'
#!/bin/sh
set -eu
[ "$#" -eq 2 ] && [ "$1" = assist ] && [ "$2" = comp ]
[ "${winid+x}" != x ] && [ "${acmeaddr+x}" != x ]
printf '%s\n' OK
STUB
chmod +x "$tmp/bin/L"
[ "$(PLAN9="$tmp" winid=42 acmeaddr='x:#0' "$tmp/bin/Lassist")" = OK ]
if PLAN9="$tmp" "$tmp/bin/Lassist" extra >/dev/null 2>&1; then
    echo 'unexpected argument accepted' >&2
    exit 1
fi
[ "$(env -u PLAN9 "$tmp/bin/Lassist")" = OK ]
printf '%s\n' 'Lassist wrapper tests passed'
