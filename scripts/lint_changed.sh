#!/usr/bin/env bash
# Formatting and clang-tidy on changed lines only, so old code does not block new work.
#
# Usage:
#   lint_changed.sh format BASE            format the lines changed since BASE
#   lint_changed.sh check-format BASE      fail if those lines are not formatted
#   lint_changed.sh check-staged           the same for staged lines (git pre-commit hook)
#   lint_changed.sh tidy BASE BUILD_DIR    clang-tidy and all warnings, reported on lines changed since BASE
set -euo pipefail
cd "$(dirname "$0")/.."

CLANG_FORMAT=${CLANG_FORMAT:-clang-format-18}
CLANG_TIDY=${CLANG_TIDY:-clang-tidy-18}
CPP_DIRS=(src include cli tests)

# Prints "path<TAB>first<TAB>last" for every block of changed lines in C and C++ files.
# Where lines were only deleted, the line after them counts as changed, as in git-clang-format.
# Arguments go to `git diff`: a commit, or --cached.
changed_ranges() {
    git -c core.quotePath=false diff -U0 --no-color --no-ext-diff --no-renames "$@" -- "${CPP_DIRS[@]}" | awk '
        /^\+\+\+ / { path = substr($0, 7); next }
        /^@@ / {
            n = split(substr($3, 2), added, ",")
            first = added[1] + 0
            count = (n > 1) ? added[2] + 0 : 1
            if (count == 0) count = 1
            if (first > 0 && path ~ /\.(c|cc|cpp|h|hpp|m|mm)$/)
                printf "%s\t%d\t%d\n", path, first, first + count - 1
        }'
}

warn_untracked() {
    git ls-files --others --exclude-standard -- "${CPP_DIRS[@]}" | { grep -E '\.(c|cc|cpp|h|hpp|m|mm)$' || true; } \
        | while read -r path; do
        echo "warning: $path is not in git yet, so it is not checked. Run: git add -N $path"
    done
}

require() {
    command -v "$1" > /dev/null || { echo "$1 is missing. Run: make install"; exit 1; }
}

# format|check|staged, then the arguments for changed_ranges.
run_format() {
    local mode=$1 path first last failed=0
    shift
    require "$CLANG_FORMAT"
    declare -A lines=()
    while IFS=$'\t' read -r path first last; do
        lines[$path]+=" --lines=$first:$last"
    done < <(changed_ranges "$@")

    for path in "${!lines[@]}"; do
        # shellcheck disable=SC2086 # one word per --lines option
        if [ "$mode" = format ]; then
            "$CLANG_FORMAT" -i ${lines[$path]} "$path"
        elif [ "$mode" = staged ]; then
            diff -u --label "a/$path" --label "b/$path" <(git show ":$path") \
                <(git show ":$path" | "$CLANG_FORMAT" --assume-filename="$path" ${lines[$path]}) || failed=1
        else
            diff -u --label "a/$path" --label "b/$path" "$path" \
                <("$CLANG_FORMAT" ${lines[$path]} "$path") || failed=1
        fi
    done
    if [ "$failed" = 1 ]; then
        echo "Changed lines are not formatted. Run: make format"
        return 1
    fi
    [ "$mode" = format ] || echo "OK: changed lines are formatted."
}

# Keeps the findings that start on a changed line (listed in $RANGES), with their notes, and all compile
# errors. --line-filter alone also keeps a finding when only one of its notes is on a changed line.
on_changed_lines() {
    awk -v root="$PWD/" -v ranges="$RANGES" '
        BEGIN { while ((getline line < ranges) > 0) { split(line, r, "\t"); n++; file[n] = r[1]; first[n] = r[2]; last[n] = r[3] } }
        /^\/[^:]+:[0-9]+:[0-9]+: (error|warning|fatal error): / {
            split($0, location, ":")
            path = location[1]
            if (index(path, root) == 1) path = substr(path, length(root) + 1)
            keep = index($0, "[clang-diagnostic-error]") > 0
            for (i = 1; i <= n && !keep; i++)
                keep = file[i] == path && location[2] + 0 >= first[i] && location[2] + 0 <= last[i]
        }
        keep { print }'
}

tidy_one() {
    local output findings status=0
    # The build adds -Werror. -Wno-error keeps compiler warnings as warnings, so the line filter applies
    # to them; .clang-tidy then turns the ones on changed lines into errors.
    output=$("$CLANG_TIDY" --quiet -p "$BUILD" --extra-arg=-Wall --extra-arg=-Wextra --extra-arg=-Wno-error \
        --line-filter="$FILTER" "$1" 2>&1) || status=$?
    findings=$(on_changed_lines <<< "$output")
    if [ -n "$findings" ]; then
        printf 'FAIL: %s\n%s\n' "$1" "$findings"
        return 1
    elif [ "$status" != 0 ] && ! grep -qE '^/[^:]+:[0-9]+:[0-9]+: ' <<< "$output"; then
        printf 'FAIL: %s (clang-tidy itself failed)\n%s\n' "$1" "$output"
        return 1
    fi
    echo "OK: $1"
}

run_tidy() {
    local base=$1 path first last
    BUILD=$2
    require "$CLANG_TIDY"
    [ -f "$BUILD/compile_commands.json" ] || { echo "$BUILD/compile_commands.json is missing. Run: make build"; exit 1; }

    RANGES=$(mktemp)
    trap 'rm -f "$RANGES"' EXIT
    changed_ranges "$base" > "$RANGES"
    declare -A lines=()
    while IFS=$'\t' read -r path first last; do
        lines[$path]+="${lines[$path]:+,}[$first,$last]"
    done < "$RANGES"
    if [ "${#lines[@]}" = 0 ]; then
        echo "OK: no C++ changes."
        return 0
    fi

    # Project sources that the build compiles, relative to the repository root.
    local root compiled
    root=$(pwd)
    compiled=$(grep -o '"file": *"[^"]*"' "$BUILD/compile_commands.json" | sed 's/^"file": *"//; s/"$//' \
        | grep -E "^$root/(src|cli|tests)/" | sed "s|^$root/||" | sort -u)

    # cmake/gates.cmake switches some warnings off for old code. -Wall -Wextra bring them back for new lines.
    FILTER=""
    local files=() header_changed=0
    for path in "${!lines[@]}"; do
        FILTER+="${FILTER:+,}{\"name\":\"$path\",\"lines\":[${lines[$path]}]}"
        case "$path" in
            *.h | *.hpp) header_changed=1 ;;
            *) if grep -qxF "$path" <<< "$compiled"; then files+=("$path")
               else echo "warning: $path is not compiled on Linux, so it was not checked."; fi ;;
        esac
    done
    FILTER="[$FILTER]"
    # A header is checked through every source file, still only on its changed lines.
    if [ "$header_changed" = 1 ]; then
        mapfile -t files <<< "$compiled"
    fi

    export CLANG_TIDY BUILD FILTER RANGES
    export -f tidy_one on_changed_lines
    printf '%s\0' "${files[@]}" | sort -zu | xargs -0 -P "$(nproc)" -I{} bash -c 'tidy_one "$1"' _ {}
}

case "${1:-}" in
    format) warn_untracked; run_format format "$2" ;;
    check-format) warn_untracked; run_format check "$2" ;;
    check-staged) run_format staged --cached ;;
    tidy) warn_untracked; run_tidy "$2" "$3" ;;
    *) sed -n '2,9p' "$0"; exit 2 ;;
esac
