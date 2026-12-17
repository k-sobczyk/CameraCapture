---
name: review-change
description: Review a branch or pull request in this repository before a human does. Use when asked to review code, best with a different model than the one that wrote it.
---

# Reviewing a change

Only read and run. Do not edit files, push or approve.

1. Read the ticket, then `git diff $(git merge-base HEAD origin/main)`. Read the whole functions around the
   change, not only the changed lines.
2. Run `make check` if its result is not already known.
3. Look for what the gates cannot see:
   - Does it do what the ticket asks, all of it and nothing else?
   - Would the new tests fail without the change? Do they check the result, or only that nothing crashed?
   - Error paths: is every file descriptor, mapping and buffer released? What if the camera disappears?
   - Threads: what is shared between `grab()`, the callback and the camera thread, and which lock protects it?
   - Image sizes: stride versus width, odd dimensions, overflow in `width * height * bytes`.
   - Public API in `include/`: can existing code break?
   - Does it silence a check instead of fixing the code: `NOLINT`, `clang-format off`, a disabled, skipped or
     deleted test, a lowered threshold, or an edit to a file that defines the gates? No tool blocks this.
4. Try to break every finding yourself before you report it. Drop the ones you cannot support.

Report each finding as `file:line`, what goes wrong and with which input, and how serious it is: **must fix**,
**should fix** or **optional**. Leave out style. If there is nothing to fix, say so in one sentence.
