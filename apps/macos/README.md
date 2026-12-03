<!-- SPDX-License-Identifier: MIT -->
# Stack Control (macOS)

A small app that starts, stops and watches one stack of `stackctl`: any `stack.toml`, from `examples/stack-demo` to a
full game server stack. It shows each service with its state and has buttons to start, stop or restart one service or
the whole stack and to open a service's log in Console.

| File | Content |
|---|---|
| `StackControl.applescript` | the window (AppleScript with AppKit); it holds no stack logic |
| `stack-control.sh` | finds a Python 3.11 or newer and runs `stackctl`; the services and their state come from `stackctl status --json` |
| `build_app.sh` | builds `Stack Control.app` with `osacompile` and puts `stack-control.sh` and a copy of `stackctl` into it |

## Build and run

    apps/macos/build_app.sh                  # writes build/apps/Stack Control.app
    open "build/apps/Stack Control.app"

No Xcode project is needed; `osacompile`, `plutil` and `codesign` come with macOS. The app is signed ad hoc for the
machine it was built on. To keep it, move it to `~/Applications`.

On the first start choose the stack file with **Choose stack file…**; the app remembers it. Python 3.11 or newer must
be installed (Homebrew: `brew install python`); an app started from the Finder does not see the PATH of a terminal, so
`stack-control.sh` also looks in `/opt/homebrew/bin` and `/usr/local/bin`. `STACK_CONTROL_PYTHON` names another one.

## What it does not do

- It does not start the stack at login; that is the service file of the stack (`server-native/stack/service/`).
- Windows and Linux: the same `stackctl` commands work there from a terminal or the service file; a tray app for them
  is planned.

## Tests

`tests/python/test_stack_control.py` runs `stack-control.sh` against a copy of `examples/stack-demo` with the PATH an
app from the Finder has. The window itself is checked by hand: build, open, start and stop the demo stack.
