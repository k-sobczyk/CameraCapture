# Scripts

Helper scripts for the ccap project. Both can be run from any directory.

Working on a change, or an agent working on a ticket? Use `make format`, `make test` and `make check` instead
(see `AGENTS.md`). They format only the lines you changed and run the same gates as CI. `format_all.sh`
reformats whole files, which turns a small change into a large diff.

- **`run_tests.sh`** - Builds and runs the GoogleTest suites (used by the CI workflows).

  ```bash
  ./scripts/run_tests.sh                 # functional (with ASAN) + performance
  ./scripts/run_tests.sh --functional    # functional tests only (with ASAN)
  ./scripts/run_tests.sh --performance   # performance tests only (no ASAN)
  ./scripts/run_tests.sh --video         # video file playback tests (uses tests/test-data/test.mp4)
  ./scripts/run_tests.sh --writer        # video writer tests (Windows only)
  ./scripts/run_tests.sh --help          # all options
  ```

- **`format_all.sh`** - Runs `clang-format` (see `.clang-format`) over `src/` and `examples/`, skipping the bundled `glfw/` and `glad/`.

  ```bash
  ./scripts/format_all.sh
  ```

For plain builds, use CMake directly:

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Debug -DCCAP_BUILD_TESTS=ON -DCCAP_BUILD_CLI=ON
cmake --build build --config Debug --parallel
```
