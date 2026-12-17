.DEFAULT_GOAL := check

# Checks that look only at your change compare the working tree with this commit.
BASE = $(shell git merge-base HEAD origin/main)

# Which compiler setup `make build` and `make test` use: dev (GCC) or clang. See CMakePresets.json.
PRESET ?= dev

JOBS ?= $(shell nproc)

# Tools come from Ubuntu 24.04. clang-format and clang-tidy carry their version in the name, so you, every
# agent and CI run the same ones.
LLVM_VERSION := 18
# libjson-xs-perl: a fast JSON parser for lcov, which otherwise warns about the slow built-in one.
APT_PACKAGES := g++ clang clang-format-$(LLVM_VERSION) clang-tidy-$(LLVM_VERSION) cmake ninja-build lcov \
	libjson-xs-perl
export CLANG_FORMAT := clang-format-$(LLVM_VERSION)
export CLANG_TIDY := clang-tidy-$(LLVM_VERSION)

# Minimum line coverage of src/ and cli/ in percent, measured by lcov. Today 66%, raise it when coverage grows.
COVERAGE_MIN := 50
# Coverage of our own code only: objects of the library, CLI and tests (not _deps), sources in src/ and cli/.
LCOV_INPUT = --quiet --directory build/cov/CMakeFiles --directory build/cov/tests \
	--include '$(CURDIR)/src/*' --include '$(CURDIR)/cli/*'

.PHONY: help  # Show this help
help:
	@echo "Dostepne cele:"
	@grep -E '^\.PHONY: [a-z].* #' Makefile \
		| sed 's/^\.PHONY: //' \
		| sort \
		| awk 'BEGIN {FS = "  *# "}; {printf "  \033[36m%-14s\033[0m %s\n", $$1, $$2}'

# --- setup --------------------------------------------------------------------

.PHONY: .linux  # Check that we are on Linux (the tests need the V4L2 headers)
.linux:
	@[ "$$(uname -s)" = Linux ] \
		|| { echo 'Uruchom to w Ubuntu (WSL), nie w Windows. Kod kamery i testy kompiluja sie tylko na Linuksie.'; exit 1; }

.PHONY: .tools  # Check that `make install` was run
.tools: .linux
	@for tool in g++ clang++ $(CLANG_FORMAT) $(CLANG_TIDY) cmake ninja lcov genhtml; do \
		command -v $$tool > /dev/null || { echo "Brak narzedzia $$tool. Uruchom: make install"; exit 1; }; \
	done

.PHONY: install  # Install the tools (apt) and download dependencies
install: .linux
	@missing=$$(for package in $(APT_PACKAGES); do dpkg -s $$package > /dev/null 2>&1 || echo $$package; done); \
	if [ -n "$$missing" ]; then \
		echo "Instaluje:" $$missing; \
		sudo apt-get update -qq && sudo apt-get install -y --no-install-recommends $$missing; \
	fi
	@mkdir -p build
	@for preset in dev asan cov; do \
		echo "Pobieram zaleznosci: $$preset"; \
		cmake --preset $$preset > build/configure-$$preset.log 2>&1 || { cat build/configure-$$preset.log; exit 1; }; \
	done

.PHONY: githooks  # Install the git hooks (checks on commit and on push)
githooks:
	chmod +x .githooks/*
	git config core.hooksPath .githooks

# --- build and test -----------------------------------------------------------

.PHONY: build  # Build the library, CLI and tests (PRESET=clang for Clang)
build: .tools
	@mkdir -p build
	@cmake --preset $(PRESET) > build/configure-$(PRESET).log 2>&1 || { cat build/configure-$(PRESET).log; exit 1; }
	cmake --build --preset $(PRESET)

.PHONY: test  # Run the tests
test: build
	ctest --preset $(PRESET) -j $(JOBS) --progress

.PHONY: asan  # Run the tests with memory and undefined behaviour checks
asan:
	@$(MAKE) --no-print-directory test PRESET=asan

.PHONY: tsan  # Run the camera tests with data race checks (not a gate yet, known races)
tsan:
	@$(MAKE) --no-print-directory build PRESET=tsan
	ctest --preset tsan -j $(JOBS) -R V4L2

.PHONY: testcov  # Run the tests and check total coverage
testcov:
	@$(MAKE) --no-print-directory build PRESET=cov
	@find build/cov -name '*.gcda' -delete
	ctest --preset cov -j $(JOBS) --progress
	@# --initial lists every compiled line at 0, so files the tests never reach count too.
	lcov --capture --initial $(LCOV_INPUT) --output-file build/cov/baseline.info
	lcov --capture $(LCOV_INPUT) --output-file build/cov/tests.info
	lcov --quiet --add-tracefile build/cov/baseline.info --add-tracefile build/cov/tests.info \
		--output-file build/cov/coverage.info
	genhtml build/cov/coverage.info --output-directory build/cov/html --quiet
	lcov --summary build/cov/coverage.info
	@lcov --summary build/cov/coverage.info --fail-under-lines $(COVERAGE_MIN) > /dev/null 2>&1 \
		|| { echo "Pokrycie linii ponizej $(COVERAGE_MIN)%. Raport: build/cov/html/index.html"; exit 1; }

# --- format and lint ----------------------------------------------------------

.PHONY: format  # Format the lines you changed
format: .tools
	bash scripts/lint_changed.sh format $(BASE)

.PHONY: lint  # Check formatting, warnings and static analysis of your change
lint: .tools
	git diff --check $(BASE) -- . ':!*.md'
	bash scripts/lint_changed.sh check-format $(BASE)
	@diff -r .agents/skills .claude/skills \
		|| { echo 'Edit only .agents/skills, then run: make skills'; exit 1; }
	@$(MAKE) --no-print-directory build PRESET=dev
	bash scripts/lint_changed.sh tidy $(BASE) build/dev

# --- everything ---------------------------------------------------------------

.PHONY: check  # Run every gate, the same ones as CI
check: lint asan testcov
	@echo "Wszystkie bramki zielone."

.PHONY: skills  # Copy .agents/skills to .claude/skills
skills:
	rm -rf .claude/skills
	cp -r .agents/skills .claude/skills

.PHONY: clean  # Remove build results
clean:
	rm -rf build
