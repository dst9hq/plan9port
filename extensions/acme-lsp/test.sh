#!/bin/sh
set -eu

root=$(CDPATH= cd -P ../.. && pwd -P)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
mkdir -p "$tmp/plan9/bin" "$tmp/tools" "$tmp/project with space"
cp "$root/bin/Lsp" "$tmp/plan9/bin/Lsp"
cat > "$tmp/plan9/bin/acme-lsp" <<'STUB'
#!/bin/sh
printf '%s\n' "$@"
STUB
cat > "$tmp/tools/git" <<'STUB'
#!/bin/sh
exit 1
STUB
for tool in clangd gopls ocamllsp pylsp; do
    printf '#!/bin/sh\nexit 0\n' > "$tmp/tools/$tool"
done
chmod +x "$tmp/plan9/bin/acme-lsp" "$tmp/tools/"*
export PLAN9="$tmp/plan9"
unset ACME_LSP_CONFIG
cd "$tmp/project with space"

PATH="$tmp/tools" "$PLAN9/bin/Lsp" > "$tmp/actual"
cat > "$tmp/expected" <<EXPECTED
-workspaces
$(pwd -P)
-server
\.c\$@c,\.h\$@c,\.(cc|cpp|cxx|hpp|hh|hxx)\$@cpp:clangd
-server
(^|/)go\.mod\$@go.mod,(^|/)go\.sum\$@go.sum,\.go\$@go:gopls serve
-server
\.ml\$@ocaml,\.mli\$@ocaml.interface:ocamllsp
-server
\.py\$@python:pylsp
EXPECTED
diff -u "$tmp/expected" "$tmp/actual"

PATH="$tmp/tools" "$PLAN9/bin/Lsp" -showconfig > "$tmp/actual"
printf '%s\n' -showconfig > "$tmp/expected"
diff -u "$tmp/expected" "$tmp/actual"

ACME_LSP_CONFIG=/example/config.toml PATH="$tmp/tools" "$PLAN9/bin/Lsp" > "$tmp/actual"
printf '\n' > "$tmp/expected"
diff -u "$tmp/expected" "$tmp/actual"

rm "$tmp/tools/clangd" "$tmp/tools/gopls" "$tmp/tools/ocamllsp" "$tmp/tools/pylsp"
if PATH="$tmp/tools" "$PLAN9/bin/Lsp" > "$tmp/actual" 2>&1; then
    echo 'expected missing-server failure' >&2
    exit 1
fi
grep -q 'no supported language server' "$tmp/actual"
rm "$PLAN9/bin/acme-lsp"
if PATH="$tmp/tools" "$PLAN9/bin/Lsp" > "$tmp/actual" 2>&1; then
    echo 'expected missing-proxy failure' >&2
    exit 1
fi
grep -q 'install acme-lsp' "$tmp/actual"
printf '%s\n' 'Lsp wrapper checks passed'
