GO ?= go
VERSION := latest
MODULE := 9fans.net/acme-lsp

.PHONY: install check
install:
	cd ../.. && root=$$(pwd -P) && GOBIN="$$root/bin" "$(GO)" install $(MODULE)/cmd/acme-lsp@$(VERSION) $(MODULE)/cmd/L@$(VERSION) $(MODULE)/cmd/acmefocused@$(VERSION)

check:
	/bin/sh -n ../../bin/Lsp
	/bin/sh test.sh
	/bin/sh completion-test.sh
