<p align="center"><img src="logo.jpg" alt="PolyShell logo" width="140"></p>

# PolyShell

**Type Bash. It runs in PowerShell.**

PolyShell is a shell for Windows that understands the Bash commands you already know. It translates each line with fixed rules, shows you what it turned it into, and runs it.

No AI. No network. The same input always gives the same result.

![PolyShell translating Bash to PowerShell, with explain and the built-in demo](polyshell-demo.gif)

```text
polyshell> grep hi a.txt
  ↳ Select-String -Pattern "hi" -CaseSensitive -Path "a.txt" | ForEach-Object { $_.Line }
hi

polyshell> rm a.txt
  ↳ Remove-Item "a.txt"

polyshell> explain tar -xzf a.tgz | head
  tar  pack or unpack archives
    -xzf  several short options together:
      -x  extract
      -z  gzip compression
      -f  the archive file name comes next
    a.tgz  argument
  |  pipe: the output of the left side becomes the input of the right side
  head  show the first lines
```

The `↳` line is the translation. You always see what really runs, so you also learn the PowerShell side while you work.

## Download (no compiling)

1. Get the zip: [PolyShell-v0.1.0-windows-x64.zip](https://github.com/GilbertZennerDev/PolyShell/releases/download/v0.1.0/PolyShell-v0.1.0-windows-x64.zip) (1.6 MB). All releases: [Releases](https://github.com/GilbertZennerDev/PolyShell/releases/latest).
2. Unzip it anywhere.
3. Double-click `polyshell.exe`.

You need [PowerShell 7](https://learn.microsoft.com/powershell/scripting/install/installing-powershell-on-windows) installed. The exe is not code-signed yet, so Windows SmartScreen may warn on the first start: click "More info", then "Run anyway". If you prefer to check first, the SHA-256 of the zip is `125e9609c9cc6f0bc1f275dbca03811c0a6473e13d1f82b09c16b1ff4c136927`.

### Linux (no compiling)

```bash
curl -LO https://github.com/GilbertZennerDev/PolyShell/releases/download/v0.1.0/PolyShell-v0.1.0-linux-x64.tar.gz
tar xzf PolyShell-v0.1.0-linux-x64.tar.gz
./PolyShell-v0.1.0-linux-x64/polyshell
```

The binary is statically linked (x86-64), so it needs no extra libraries. Tested on Ubuntu 26.04 (WSL). SHA-256 of the archive: `906868b0b8d658b288435d835515cb5c8d4aa99f11eb322cafc1f1e1c3ab00c7`. On Linux the lines run in Bash; PowerShell is only needed if you want to run `.ps1` scripts.

## Try it in 30 seconds

1. Start `polyshell`.
2. Type `demo`. Seven small steps, written to a folder called `polyshell-demo` only. Nothing else is touched.
3. Type `explain` in front of any command you do not understand.

## What it does

- **Bash to PowerShell** with a rule table for commands and flags, plus pipes, redirects and chaining. Bash, PowerShell or neutral is detected per line.
- **Plain sentences:** `list files`, `make folder x`, `where am i`, `read file.txt`, `delete x`.
- **Unknown commands** go straight to PowerShell, unchanged.
- **`explain`:** what a command does, part by part, offline.
- **`next`:** what to type next, from what you just did (rules, not AI).
- **`demo list`:** 7 everyday jobs (multi-line scripts, loops, `find -exec`) shown step by step.
- **`guide`:** a few questions, then which programming language fits your project.
- **`cc` / `compile`:** finds a compiler and builds.
- **Scripts by name:** `deploy.ps1`, `tool.sh`, `x.py` and `hello.alb` ([albus](https://github.com/GilbertZennerDev) programs) start without naming the interpreter, also via `exec NAME`. albus needs Python and is found through `ALBUS_HOME` (the folder with `albus.py`).
- **Comfort:** Tab completion, line editor, Ctrl+C stops a running script, separate windows with `new`, VS Code terminal profile.

## Window mode (Windows, optional)

`polyshell-gui` is a window with several terminals side by side and a "what next" sidebar. It colours output, remembers lines (Up/Down), completes names (Tab), stops a running line (Ctrl+C) and queues what you type while it runs. Ctrl+M switches to a thought map: your goal in the middle, every command hangs itself on as a branch, and a plain-language line (`add ...`, `done ...`, `help`) organises it. Everyday comforts: Ctrl+wheel zooms the text, Ctrl+L clears, Alt+1..9 switches terminal, clicking a typed line reuses it, F1 lists all shortcuts, a header chip shows how long a command took or its error code. Type `gui` in the terminal (also inside VS Code) to open it in the current folder. Build it with `cmake -S . -B build-gui -DPOLYSHELL_GUI=ON`.
Limits: no full-screen programs (vim, ssh); aliases, `explain` and `theme` as typed commands are only in the console shell for now.

## Build it yourself (optional)

Only if you want to change the code. You need CMake and a C++ compiler. On Windows:

```powershell
cmake -S . -B out/vs
cmake --build out/vs --config Release
./out/vs/Release/polyshell.exe
```

Run the tests:

```powershell
./out/vs/Release/translate_test.exe tests/translate_cases.txt   # 666 translation cases
cd out/vs; ctest -C Release                                      # 14 test targets
```

`deploy.ps1` does both steps in one go.

## Honest limits

- Windows with PowerShell 7 is the main target. Linux with Bash works too (tested on Ubuntu 26.04 under WSL; the `.ps1` script tests need `pwsh` and were not run there). **macOS/zsh is not tested.**
- It is a translator with a fixed rule table, not a full Bash. If a command or flag is not in the table, it is passed on to PowerShell as it is.
- `cd NAME` searches a fixed list of folders (set for my machine). Change it before you rely on it.
- Programs that need the keyboard (python, ssh, vim) run in their own way.

## Built with

C++ (CMake), about 14,000 lines in `src/`. A student project from 42 Luxembourg.