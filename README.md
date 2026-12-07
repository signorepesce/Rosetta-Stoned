# Rosetta Stoned

<img src="logo.png" alt="Rosetta Stoned" width="320">

*So you'll never forget your pen again — or at least your editor.*

The dude was handed the secrets of the universe and had nothing to write them down with.
Rosetta Stoned is for the rest of us: a small, very fast macOS editor and C/C++ workbench, vibe coded in C,
that is already open before the revelation fades.

- Opens huge files and whole projects instantly
- Run and debug C and C++ with lldb: watches, memory with struct layouts, stack frames, malloc blocks and watchpoints
- The Rosetta Toolkit: numbers, text, bits, byte order, CRCs and the ASCII table on one page
- Problems with MISRA C and CERT C checks, sanitizers, a profiler, leak checks and Git
- C and C++ turned into assembly, line by line
- Never downloads or installs anything — it uses the tools already on your Mac and tells you how to get the rest

## Languages

| Language | Run | Debug | Language server |
|---|---|---|---|
| C | cc | lldb | clangd |
| C++ | c++ | lldb | clangd |
| Assembly | cc | lldb | |
| Fortran | gfortran | lldb | |
| Ada | gnatmake | | |
| Go | go run | | gopls |
| Shell | sh | | bash-language-server |
| SQL | sqlite3 | | sqls |
| LaTeX | pdflatex | | texlab |
| CMake | cmake | | neocmakelsp |
| Makefile | make | | |

All of them get syntax highlighting and the Code Map. Markdown, plain text and manual pages open too.

## Build

```
./build            # builds "Rosetta Stoned.app"
./build run        # builds and opens it
./build selftest   # drives the whole app headless
```
