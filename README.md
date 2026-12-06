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
- **Comfort:** Tab completion, line editor, Ctrl+C stops a running script, separate windows with `new`, VS Code terminal profile.

## Build it

You need CMake and a C++ compiler. On Windows:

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

- Windows with PowerShell 7 is the main target. Linux with Bash works too. **macOS/zsh is not tested.**
- It is a translator with a fixed rule table, not a full Bash. If a command or flag is not in the table, it is passed on to PowerShell as it is.
- `cd NAME` searches a fixed list of folders (set for my machine). Change it before you rely on it.
- Programs that need the keyboard (python, ssh, vim) run in their own way.

## Built with

C++ (CMake), about 14,000 lines in `src/`. A student project from 42 Luxembourg.