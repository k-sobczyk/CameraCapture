---
name: fix-gates
description: Understand and fix a failing quality gate (make lint, make asan, make testcov, make check, a git hook or the CI job "gate"). Use whenever one of them is red.
---

# Fixing a red gate

Run only the failing gate until it is green, then `make check` once. CI runs the same commands.

| Message | Meaning | What to do |
|---|---|---|
| A diff and `Changed lines are not formatted` | Formatting of changed lines | `make format` |
| `trailing whitespace` | Spaces at the end of a line | Remove them |
| `[bugprone-…]`, `[clang-analyzer-…]`, `[performance-…]` | clang-tidy found a likely bug | Fix the cause. Documentation: `https://clang.llvm.org/extra/clang-tidy/checks/<group>/<name>.html` |
| `[clang-diagnostic-…]`, `-Werror=…` | Compiler warning | Fix it, do not cast it away blindly |
| `cognitive complexity` | The new function is too tangled | Split it |
| `AddressSanitizer: …` | Memory bug: out of bounds, use after free, leak | The first stack frame in `src/` or `cli/` is the place to start |
| `runtime error: …` | Undefined behaviour | Fix it. Never extend `ubsan.supp` |
| `Pokrycie linii ponizej N%` after `lcov --summary` | Total line coverage dropped below the limit | Add tests. `build/cov/html/index.html` shows the uncovered lines |

- A test that fails only sometimes is a bug in the test or the code. Reproduce it:
  `build/dev/tests/ccap_v4l2_test --gtest_filter=<name> --gtest_repeat=200 --gtest_break_on_failure`.
- Red on code you did not touch? Check `git stash && make check`. If `main` is red too, stop and report it.
- After three honest attempts, stop and write in the pull request what fails, what you tried and what you think
  the cause is.
