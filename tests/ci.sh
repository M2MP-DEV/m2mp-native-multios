#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The steps of the CI for Linux and macOS. .github/workflows/ci.yml calls this script with one job name, so a run on
# a developer machine uses the same commands as the one on GitHub. Windows runs its steps in the workflow itself.
#
#   tests/ci.sh server        Python tests and the server core (tests/run_all.sh)
#   tests/ci.sh stack-demo    examples/stack-demo end to end; with STACK_DEMO_REQUIRE_DB=1 the private database too
#   tests/ci.sh client        client layer, render, sound, platform-demo, Python 2.7 (tests/build_client.sh)
#   tests/ci.sh app           Stack Control.app (macOS only)
#   tests/ci.sh check         tree check, links of the documentation, Python and shell syntax, secrets (gitleaks)
#   tests/ci.sh all           all of them in this order; app only on macOS
#
# PYTHON: the interpreter (default python3). The client job downloads the pinned libraries (FETCH_DEPS_CACHE: offline).
set -euo pipefail
cd "$(dirname "$0")/.."
py="${PYTHON:-python3}"

job_server() { bash tests/run_all.sh; }

job_stack_demo() {
    if [ "${STACK_DEMO_REQUIRE_DB:-0}" = 1 ]; then "$py" tests/stack_demo.py --require-db; else "$py" tests/stack_demo.py; fi
}

job_client() { bash tests/build_client.sh; }

job_app() {
    [ "$(uname -s)" = Darwin ] || { echo "app: macOS only, skipped"; return 0; }
    sh apps/macos/build_app.sh build/apps
}

job_check() {
    "$py" -I tools/check_tree.py
    "$py" -I tools/check_links.py
    "$py" -m compileall -q tools server-native/stack/m2native_stack tests client-native/render/shaders examples
    # one bash -n per script, names separated by NUL (a path with spaces stays one name)
    if git rev-parse --is-inside-work-tree >/dev/null 2>&1; then
        git ls-files -z '*.sh' | xargs -0 -n 1 bash -n
    else
        find . -name '*.sh' -not -path './build/*' -not -path './.git/*' -print0 | xargs -0 -n 1 bash -n
    fi
    # secrets: gitleaks with the default rules (.gitleaks.toml); the CI downloads a pinned release, locally it is used
    # when installed (GITLEAKS names the program)
    local gitleaks="${GITLEAKS:-$(command -v gitleaks || true)}"
    if [ -z "$gitleaks" ]; then
        echo "note: gitleaks not installed, secret scan skipped (the CI runs it)"
    elif git rev-parse --is-inside-work-tree >/dev/null 2>&1; then
        "$gitleaks" git --no-banner --redact --config .gitleaks.toml .
    else
        "$gitleaks" dir --no-banner --redact --config .gitleaks.toml .
    fi
    echo "check ok"
}

run() {
    echo "== $1"
    case "$1" in
        server) job_server ;;
        stack-demo) job_stack_demo ;;
        client) job_client ;;
        app) job_app ;;
        check) job_check ;;
        *) echo "unknown job: $1 (server, stack-demo, client, app, check, all)" >&2; return 2 ;;
    esac
}

[ $# -ge 1 ] || { awk 'NR > 2 && /^#/ { sub(/^# ?/, ""); print; next } NR > 2 { exit }' "$0"; exit 2; }
if [ "$1" = all ]; then
    for job in check server stack-demo client app; do run "$job"; done
    echo "ci: all jobs passed"
else
    for job in "$@"; do run "$job"; done
fi
