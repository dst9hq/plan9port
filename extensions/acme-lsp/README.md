# Acme language servers

Optional integration of upstream https://github.com/9fans/acme-lsp
(v0.14.0). No modifications to Acme or the base build are required.

## Install

After the normal plan9port INSTALL, with Go 1.23 or newer installed:

    make -C "$PLAN9/extensions/acme-lsp" check
    make -C "$PLAN9/extensions/acme-lsp" install

This installs `acme-lsp` and `L` in `$PLAN9/bin`. The Go toolchain
may require network access for the pinned upstream module and dependencies.
The normal plan9port build remains independent of Go.

Install the language servers you actually use separately and ensure their
executables are on PATH before starting Acme. Supported convenience mappings:

- C/C++: `clangd` (Apple developer tools or Homebrew LLVM)
- Go: `gopls` (`go install golang.org/x/tools/gopls@latest`)
- OCaml: `ocamllsp` (use the active opam switch)
- Python: `pylsp` (install in your chosen Python environment)

For C/C++, supply a project-appropriate compilation database if needed.
OCaml and Python mappings are convenience defaults, not validated compatibility
claims. Use the upstream configuration to adjust language IDs and settings.

## Start

Start `plumber` if it is not already running, then launch Acme from your
project directory with `$PLAN9/bin` and the server executables on PATH.
Execute `Lsp` in a project file's tag using button 2, or run `Lsp` in another
terminal with the same Plan 9 namespace while Acme is running. It runs the
proxy in the foreground, selecting installed servers and the current Git
root (or working directory). Start only one proxy per Acme namespace.
Use Ctrl-C in the launching terminal to stop it. When launching from Acme,
use Acme's `Kill` command with `Lsp` to stop the running command.

With explicit arguments, `Lsp` forwards them unchanged. Example:

    Lsp -server '\.c$@c,\.h$@c:clangd' -workspaces /path/to/project

For a custom TOML configuration, set `ACME_LSP_CONFIG` before starting Acme
and the proxy, or launch upstream `acme-lsp` directly with its normal
configuration lookup. Automatic mappings are added only when `Lsp` receives
no arguments and `ACME_LSP_CONFIG` is unset; they take precedence over
matching handlers in any default user config. `Lsp -showconfig` displays
upstream configuration without adding convenience mappings.

The proxy uses upstream namespace/socket defaults. Diagnostics appear in
`/LSP/Diagnostics`. Upstream normally formats and organizes imports on Put
unless configured otherwise; inspect the buffer and save again if necessary.
Formatting can override indentation, including soft-tab preferences from
Patch 001. Configure the language server or disable `FormatOnPut` and
`CodeActionsOnPut` if desired.

## Acme tag commands

Select a symbol in the body, then execute the desired entire command in its tag:

    L def
    L refs
    L hov
    L sig
    L comp -e
    L fmt
    L rn newname
    L syms
    L ws+

`L def` uses the plumber; `L def -p` prints the location instead.
`L ws+` adds the current directory as a workspace.

## Acceptance on the target machine

1. Run `make check` and `make install` here. Confirm `go version -m` on both
   installed executables identifies v0.14.0.
2. Open a C or Go project in Acme and execute `Lsp` in a project file tag.
3. Select a known symbol and execute `L def`, `L refs`, and `L hov`.
4. Introduce a type or syntax error, save, and check `/LSP/Diagnostics`.
5. Correct the error; confirm diagnostics clear. Test `L fmt` and inspect/save
   the result. Ensure normal Acme operation without the proxy.
6. Stop the proxy and restart it. Ensure the existing soft-tab behavior is
   unchanged when formatting is not invoked.

The local wrapper tests use stub executables; they do not validate LSP,
9P, Go module downloads, or macOS graphical behavior.
