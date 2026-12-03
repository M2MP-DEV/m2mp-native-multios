#!/bin/sh
# SPDX-License-Identifier: MIT
# The part of Stack Control.app that runs stackctl: it finds a Python 3.11 or newer (an app started from the Finder
# has only /usr/bin and /bin on its PATH) and calls the stackctl next to this script.
#
#   stack-control.sh python                               the Python it uses
#   stack-control.sh <stack.toml> status                  stackctl status --json (exit 3: not every service runs)
#   stack-control.sh <stack.toml> start|stop|restart [service]
#
# STACKCTL: another stackctl; STACK_CONTROL_PYTHON: the Python to use.
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
stackctl="${STACKCTL:-$here/stack/stackctl}"

find_python() {
	# full paths first: from the Finder the PATH has only /usr/bin and /bin, and /usr/bin/python3 on a Mac without the
	# Command Line Tools opens the dialog that offers to install them, so it is the last choice
	for candidate in "${STACK_CONTROL_PYTHON:-}" \
		/opt/homebrew/bin/python3 /opt/homebrew/bin/python3.14 /opt/homebrew/bin/python3.13 /opt/homebrew/bin/python3.12 \
		/opt/homebrew/bin/python3.11 /usr/local/bin/python3 /usr/local/bin/python3.14 /usr/local/bin/python3.13 \
		/usr/local/bin/python3.12 /usr/local/bin/python3.11 /Library/Frameworks/Python.framework/Versions/Current/bin/python3 \
		python3 /usr/bin/python3; do
		[ -n "$candidate" ] || continue
		path="$(command -v "$candidate" 2>/dev/null)" || continue
		if "$path" -c 'import sys; sys.exit(0 if sys.version_info >= (3, 11) else 1)' >/dev/null 2>&1; then
			printf '%s\n' "$path"
			return 0
		fi
	done
	return 1
}

python="$(find_python)" || {
	echo "No Python 3.11 or newer found (Homebrew: brew install python, or set STACK_CONTROL_PYTHON)." >&2
	exit 2
}
[ "${1:-}" = python ] && { printf '%s\n' "$python"; exit 0; }

config="${1:?stack file}"
command="${2:?command}"
[ -f "$config" ] || { echo "The stack file does not exist: $config" >&2; exit 2; }
[ -f "$stackctl" ] || { echo "stackctl not found: $stackctl" >&2; exit 2; }
# the services of the stack see the same programs as in a terminal (python3, mariadbd from Homebrew)
PATH="$(dirname "$python"):/opt/homebrew/bin:/opt/homebrew/sbin:/usr/local/bin:$PATH"
export PATH
config="$(cd "$(dirname "$config")" && pwd)/$(basename "$config")"
cd "$(dirname "$config")"
case "$command" in
	status) exec "$python" "$stackctl" -c "$config" status --json ;;
	start|stop|restart)
		if [ -n "${3:-}" ]; then exec "$python" "$stackctl" -c "$config" "$command" "$3"; fi
		exec "$python" "$stackctl" -c "$config" "$command" ;;
	*) echo "unknown command: $command" >&2; exit 2 ;;
esac
