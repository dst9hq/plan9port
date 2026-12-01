# Patch 003: completion

Requires Patch 002 and its pinned acme-lsp version. From the plan9port root:

    make -C extensions/acme-lsp check
    make -C extensions/acme-lsp install
    (cd src/cmd/acme && mk install)

Restart Acme and start `Lsp` from a source-file tag. Ensure the appropriate
language server is installed and the project is registered as a workspace.

## On-demand completion

Place the caret in a named, non-directory file body and press Control-N.
Acme commits pending typing and asynchronously runs `L comp -e` with that
window's ID using its existing external-command machinery. A single supported
completion edit is applied; multiple candidates are printed to the ordinary
Acme command-output window. Narrow the prefix and try again. Wait for the
request to finish before typing, moving the caret, or requesting completion
again: upstream completion does not guarantee stale-edit rejection.

No text is inserted by the key itself. The shortcut ignores tags, directory
windows, unnamed windows and nonempty selections. Tab and Control-F/Insert
retain their existing indentation and filename completion behavior.

## Optional live suggestions (experimental upstream feature)

In a host terminal with the same Plan 9 namespace as Acme, start one
`acmefocused` process (keep it running):

    acmefocused

Execute `Lassist` in an Acme tag once. It starts the upstream read-only
`L assist comp` window `/LSP/assist/comp`. Move the mouse into a source window
to generate a focus event and type. Upstream polls cursor-position changes
about once per second. It does not insert text. Close the window with Del.
Do not start multiple instances. Stop acmefocused when done.

This is not a popup picker, snippet engine, or automatic insertion-on-type.
The pinned upstream supports only certain completion edit shapes, and does
not implement a general interactive candidate-selection interface.

## Target acceptance

- With Lsp running, type a unique symbol prefix and use Control-N. Verify
  the intended edit, then Undo. Verify unsaved text participates in requests.
- For an ambiguous prefix, verify candidates are listed without insertion.
- Verify no-match or unavailable server errors leave the source intact.
- Select a nonempty range, or use a tag or directory; Control-N must not edit.
- Verify Control-F/Insert still completes filenames, and Spaces/Tab retain
  Patch 001 behavior.
- Open two different files; request completion in each and verify targeting.
- Start acmefocused and Lassist, move between files, verify suggestions
  refresh without edits, then Del the assist window.
- Confirm the key reaches Acme on the host's graphical backend.

The wrapper smoke tests do not substitute for these graphical and language
server tests.
