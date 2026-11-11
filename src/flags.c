#include "flags.h"
typedef struct { const char *group, *flag, *doc; } FlagDoc;
static const FlagDoc FD[] = {
    { "Warnings", "-Wall", "turns on the most useful warnings: unused variables, missing return, printf format mistakes, suspicious assignments in if, uninitialised use and more. Always worth having." },
    { "Warnings", "-Wextra", "extra warnings on top of -Wall: unused parameters, signed/unsigned comparisons, missing field initialisers, empty bodies after if." },
    { "Warnings", "-Wpedantic", "warns about everything the chosen C/C++ standard does not allow (compiler extensions), so the code stays portable. Same as -pedantic." },
    { "Warnings", "-pedantic", "same as -Wpedantic: warn about code that is not strict standard C/C++." },
    { "Warnings", "-pedantic-errors", "like -pedantic, but non-standard code is an error instead of a warning." },
    { "Warnings", "-Werror", "turns every warning into an error, so the program does not build until all warnings are fixed." },
    { "Warnings", "-w", "hides all warnings. Not recommended: warnings usually point at real bugs." },
    { "Warnings", "-Weverything", "clang only: literally every warning clang has — very noisy, useful to discover warnings, usually combined with -Wno-… to silence some." },
    { "Warnings", "-Wshadow", "warns when a local variable hides another variable with the same name (an outer local, a parameter or a global)." },
    { "Warnings", "-Wconversion", "warns about implicit conversions that can change a value: double → int, long → int, int → char." },
    { "Warnings", "-Wsign-conversion", "warns about implicit conversions between signed and unsigned, e.g. -1 becoming 4294967295." },
    { "Warnings", "-Wsign-compare", "warns when a signed and an unsigned number are compared (i < strlen(s) with int i)." },
    { "Warnings", "-Wdouble-promotion", "warns when a float is silently turned into a double — costly on small processors." },
    { "Warnings", "-Wformat=2", "stricter printf/scanf checks, including format strings that are not literals (a security risk)." },
    { "Warnings", "-Wformat", "checks that printf/scanf arguments match the % placeholders." },
    { "Warnings", "-Wnull-dereference", "warns about paths where a NULL pointer is dereferenced." },
    { "Warnings", "-Wcast-qual", "warns when a cast removes const, e.g. (char *)\"literal\"." },
    { "Warnings", "-Wcast-align", "warns when a pointer cast can produce a misaligned access." },
    { "Warnings", "-Wundef", "warns when an undefined macro is used in #if (it silently counts as 0)." },
    { "Warnings", "-Wvla", "warns about variable-length arrays (int a[n]) — they can overflow the stack." },
    { "Warnings", "-Wstrict-prototypes", "warns about function declarations without parameter types, like int f(); in C (use int f(void);)." },
    { "Warnings", "-Wmissing-prototypes", "warns about non-static functions defined without a previous declaration — usually a missing header or a missing static." },
    { "Warnings", "-Wunused", "warns about unused variables, functions, parameters, labels and values." },
    { "Warnings", "-Wuninitialized", "warns about variables used before a value was given to them." },
    { "Warnings", "-Wimplicit-fallthrough", "warns when a switch case falls into the next one without break." },
    { "Warnings", "-Wswitch-enum", "warns when a switch on an enum does not list every value, even with a default." },
    { "Warnings", "-Wfloat-equal", "warns about == and != between floating-point numbers, which rarely does what you want." },
    { "Warnings", "-Wpointer-arith", "warns about arithmetic on void * or function pointers." },
    { "Warnings", "-Wwrite-strings", "C: gives string literals the type const char[], so writing into \"text\" is caught." },
    { "Warnings", "-Wmissing-declarations", "warns about global functions that have no declaration in a header." },
    { "Warnings", "-Wold-style-cast", "C++: warns about C-style casts (int)x — prefer static_cast and friends." },
    { "Warnings", "-Wnon-virtual-dtor", "C++: warns when a class with virtual functions has a non-virtual destructor." },
    { "Warnings", "-Woverloaded-virtual", "C++: warns when a function hides a virtual function of a base class instead of overriding it." },
    { "Warnings", "-Wcomma", "clang: warns about suspicious uses of the comma operator." },
    { "Warnings", "-Wunreachable-code", "warns about code that can never run." },
    { "Optimisation", "-O0", "no optimisation (the default): fastest to compile, every line and variable visible in the debugger." },
    { "Optimisation", "-O1", "basic optimisation: smaller and faster code, still fairly easy to debug." },
    { "Optimisation", "-O2", "the usual optimisation for releases: much faster code, no risky tricks." },
    { "Optimisation", "-O3", "aggressive optimisation: more inlining and loop vectorisation; sometimes faster than -O2, sometimes bigger." },
    { "Optimisation", "-Os", "optimise for small code size." },
    { "Optimisation", "-Oz", "clang: optimise even harder for size than -Os." },
    { "Optimisation", "-Og", "optimise as far as possible without hurting debugging." },
    { "Optimisation", "-Ofast", "-O3 plus -ffast-math: fastest, but floating-point results may differ from the standard." },
    { "Optimisation", "-ffast-math", "lets the compiler reorder and simplify floating-point maths (no NaN/infinity checks) — faster, slightly different results." },
    { "Optimisation", "-flto", "link-time optimisation: optimises across all .c files at link time." },
    { "Optimisation", "-march=native", "uses every instruction of this exact processor (the program may not run on older machines)." },
    { "Optimisation", "-mcpu=native", "Apple silicon / ARM: tune and use the instructions of this processor." },
    { "Optimisation", "-funroll-loops", "repeats loop bodies to save loop overhead." },
    { "Optimisation", "-fno-inline", "never inline functions — easier to follow in the debugger and in profiles." },
    { "Optimisation", "-fomit-frame-pointer", "frees a register by not keeping frame pointers (harder to get stack traces)." },
    { "Optimisation", "-fno-omit-frame-pointer", "keeps frame pointers so profilers and sanitizers get exact call stacks." },
    { "Debugging", "-g", "adds debug information (lines, variables, types) so the debugger can step through the source." },
    { "Debugging", "-g3", "debug information including #define macros." },
    { "Debugging", "-ggdb", "debug information tuned for gdb." },
    { "Debugging", "-glldb", "debug information tuned for lldb." },
    { "Debugging", "-gline-tables-only", "only line numbers — enough for stack traces, small binaries." },
    { "Debugging", "-DNDEBUG", "defines NDEBUG, which turns every assert() into nothing (release builds)." },
    { "Standard", "-std=c89", "ISO C 1989/1990 (ANSI C): no // comments in strict mode, declarations only at the top of blocks." },
    { "Standard", "-std=c90", "same as C89." },
    { "Standard", "-ansi", "same as -std=c89 for C, -std=c++98 for C++." },
    { "Standard", "-std=c99", "ISO C99: // comments, declarations anywhere, for (int i…), stdint.h, bool, inline, variable-length arrays." },
    { "Standard", "-std=c11", "ISO C11: _Generic, _Static_assert, anonymous structs, threads.h, atomics, aligned memory." },
    { "Standard", "-std=c17", "ISO C17/C18: C11 with defect fixes — a safe modern choice." },
    { "Standard", "-std=c18", "same as C17." },
    { "Standard", "-std=c23", "ISO C23: bool/true/false keywords, nullptr, constexpr, typeof, auto, [[attributes]], #embed, binary literals, digit separators 1'000." },
    { "Standard", "-std=c2x", "the C23 draft name — same as -std=c23." },
    { "Standard", "-std=gnu89", "C89 plus GNU extensions." },
    { "Standard", "-std=gnu99", "C99 plus GNU extensions." },
    { "Standard", "-std=gnu11", "C11 plus GNU extensions." },
    { "Standard", "-std=gnu17", "C17 plus GNU extensions (statement expressions, typeof, __attribute__) — Rosetta Stoned's default for C." },
    { "Standard", "-std=gnu23", "C23 plus GNU extensions." },
    { "Standard", "-std=c++98", "ISO C++98/03: classes, templates, the STL." },
    { "Standard", "-std=c++03", "same as C++98 with fixes." },
    { "Standard", "-std=c++11", "C++11: auto, lambdas, move semantics, nullptr, range-for, smart pointers, threads." },
    { "Standard", "-std=c++14", "C++14: generic lambdas, make_unique, relaxed constexpr." },
    { "Standard", "-std=c++17", "C++17: if constexpr, structured bindings, optional, variant, string_view, filesystem." },
    { "Standard", "-std=c++20", "C++20: concepts, ranges, coroutines, modules, <=>, std::span, std::format — Rosetta Stoned's default for C++." },
    { "Standard", "-std=c++23", "C++23: std::print, std::expected, deducing this, std::mdspan." },
    { "Standard", "-std=c++26", "C++26 (work in progress): reflection and more, as far as the compiler supports it." },
    { "Standard", "-std=c++2c", "the C++26 draft name." },
    { "Standard", "-std=gnu++17", "C++17 plus GNU extensions." },
    { "Standard", "-std=gnu++20", "C++20 plus GNU extensions." },
    { "Sanitizers", "-fsanitize=address", "AddressSanitizer: stops at out-of-bounds access, use after free, double free and leaks — about 2× slower." },
    { "Sanitizers", "-fsanitize=undefined", "UndefinedBehaviorSanitizer: signed overflow, bad shifts, null misuse, misaligned access, division by zero." },
    { "Sanitizers", "-fsanitize=address,undefined", "both AddressSanitizer and UndefinedBehaviorSanitizer — the best everyday bug finder." },
    { "Sanitizers", "-fsanitize=thread", "ThreadSanitizer: finds data races between threads — 5–15× slower, not together with address." },
    { "Sanitizers", "-fsanitize=leak", "LeakSanitizer alone: reports memory never freed." },
    { "Sanitizers", "-fsanitize=integer", "clang: also unsigned overflow and lossy integer conversions (not undefined behaviour, but often bugs)." },
    { "Sanitizers", "-fsanitize=bounds", "checks array indexes against the array size." },
    { "Sanitizers", "-fsanitize=nullability", "clang: checks _Nonnull pointers." },
    { "Sanitizers", "-fno-sanitize-recover=all", "stop at the first sanitizer error instead of continuing." },
    { "Sanitizers", "-fsanitize-trap=undefined", "undefined behaviour traps immediately, without the runtime library." },
    { "Preprocessor", "-D", "-DNAME or -DNAME=value defines a macro, as if #define NAME value were at the top of every file." },
    { "Preprocessor", "-U", "-UNAME removes a macro definition." },
    { "Preprocessor", "-I", "-Idir adds a folder where #include \"…\" and <…> look for headers." },
    { "Preprocessor", "-isystem", "-isystem dir: like -I, but warnings inside those headers are hidden." },
    { "Preprocessor", "-include", "-include file.h: includes a header at the top of every file." },
    { "Preprocessor", "-E", "only runs the preprocessor and prints the result (macros expanded, #includes inserted)." },
    { "Preprocessor", "-MMD", "writes a .d dependency file listing the headers each file uses (for make)." },
    { "Linking", "-l", "-lname links the library libname (.dylib or .a), e.g. -lm maths, -lpthread threads, -lcurl." },
    { "Linking", "-lm", "links the maths library (sqrt, sin, pow …) — on macOS it is part of libSystem anyway." },
    { "Linking", "-lpthread", "links POSIX threads — on macOS built in, harmless." },
    { "Linking", "-pthread", "enables threads for both compiling and linking." },
    { "Linking", "-L", "-Ldir adds a folder where -l looks for libraries." },
    { "Linking", "-framework", "-framework Name links a macOS framework, e.g. -framework Cocoa." },
    { "Linking", "-Wl,", "-Wl,option passes an option straight to the linker, e.g. -Wl,-dead_strip." },
    { "Linking", "-rpath", "where the program looks for .dylib libraries when it starts." },
    { "Linking", "-shared", "builds a shared library instead of a program." },
    { "Linking", "-dynamiclib", "macOS: builds a .dylib." },
    { "Linking", "-static", "static linking — not supported for programs on macOS." },
    { "Code generation", "-c", "compile only, produce an object file (.o) without linking." },
    { "Code generation", "-S", "produce assembly (.s) instead of machine code — to see what the compiler made." },
    { "Code generation", "-o", "-o file chooses the output file name." },
    { "Code generation", "-x", "-x c / -x c++ tells the compiler the language regardless of the file extension." },
    { "Code generation", "-fPIC", "position-independent code, needed for shared libraries." },
    { "Code generation", "-fno-exceptions", "C++: turns off exceptions (smaller, no try/catch)." },
    { "Code generation", "-fno-rtti", "C++: turns off dynamic_cast and typeid information." },
    { "Code generation", "-fstack-protector-strong", "adds canaries that detect stack buffer overflows at run time." },
    { "Code generation", "-D_FORTIFY_SOURCE=2", "makes memcpy, strcpy, sprintf … check buffer sizes at run time (needs -O1 or more)." },
    { "Code generation", "-fwrapv", "signed integer overflow wraps around instead of being undefined behaviour." },
    { "Code generation", "-ftrapv", "signed integer overflow stops the program." },
    { "Code generation", "-fno-strict-aliasing", "allows accessing memory through pointers of different types (type punning) safely." },
    { "Code generation", "-funsigned-char", "plain char is unsigned (0…255) instead of signed." },
    { "Code generation", "-fno-common", "each global variable must be defined once (catches duplicate definitions)." },
    { "Code generation", "-fvisibility=hidden", "symbols are private to the library unless marked visible." },
    { "Diagnostics", "-fsyntax-only", "only checks the code for errors, produces nothing." },
    { "Diagnostics", "-ferror-limit=", "-ferror-limit=N stops after N errors (0 = no limit)." },
    { "Diagnostics", "-fdiagnostics-color", "coloured error messages." },
    { "Diagnostics", "-save-temps", "keeps the intermediate files (.i preprocessed, .s assembly, .o)." },
    { "Diagnostics", "-ftime-trace", "clang: writes a JSON timeline of where compile time goes." },
    { "Diagnostics", "-H", "prints every header that gets included, with its nesting." },
    { "Diagnostics", "-v", "shows the exact commands and search paths the compiler uses." },
};
static const char *const PREFIX[] = { "-D", "-U", "-I", "-L", "-l", "-Wl,", "-ferror-limit=" };
int flag_doc(const char *f, char *out, size_t cap) {
    if (!f || f[0] != '-' || !cap) return 0;
    out[0] = 0;
    for (size_t i = 0; i < PAP_COUNTOF(FD); i++)
        if (!strcmp(FD[i].flag, f)) { snprintf(out, cap, "%s", FD[i].doc); return 1; }
    if (!strncmp(f, "-Wno-", 5)) { snprintf(out, cap, "turns the warning -W%s off.", f + 5); return 1; }
    if (!strncmp(f, "-Werror=", 8)) { snprintf(out, cap, "turns only the warning -W%s into an error.", f + 8); return 1; }
    if (!strncmp(f, "-std=", 5)) { snprintf(out, cap, "selects the language standard %s.", f + 5); return 1; }
    if (!strncmp(f, "-fsanitize=", 11)) { snprintf(out, cap, "turns on the sanitizer(s) %s: run-time checks that stop at the first bug of that kind.", f + 11); return 1; }
    if (!strncmp(f, "-O", 2)) { snprintf(out, cap, "optimisation level %s.", f + 2); return 1; }
    if (!strcmp(f, "-l") || !strcmp(f, "-L") || !strcmp(f, "-I") || !strcmp(f, "-D")) return 0;
    for (size_t i = 0; i < PAP_COUNTOF(PREFIX); i++) {
        size_t n = strlen(PREFIX[i]);
        if (strncmp(f, PREFIX[i], n)) continue;
        for (size_t k = 0; k < PAP_COUNTOF(FD); k++)
            if (!strcmp(FD[k].flag, PREFIX[i])) {
                if (!strcmp(PREFIX[i], "-l")) snprintf(out, cap, "links the library lib%s.", f + 2);
                else if (!strcmp(PREFIX[i], "-I")) snprintf(out, cap, "adds %s to the folders searched by #include.", f + 2);
                else if (!strcmp(PREFIX[i], "-L")) snprintf(out, cap, "adds %s to the folders searched for -l libraries.", f + 2);
                else if (!strcmp(PREFIX[i], "-D")) snprintf(out, cap, "defines the macro %s (as #define at the top of every file).", f + 2);
                else snprintf(out, cap, "%s", FD[k].doc);
                return 1;
            }
    }
    if (!strncmp(f, "-W", 2)) { snprintf(out, cap, "turns on the warning %s — see man clang for the details.", f); return 1; }
    if (!strncmp(f, "-fno-", 5)) { snprintf(out, cap, "turns off the compiler feature -f%s — see man clang.", f + 5); return 1; }
    if (!strncmp(f, "-f", 2)) { snprintf(out, cap, "compiler feature switch — see man clang for %s.", f); return 1; }
    if (!strncmp(f, "-m", 2)) { snprintf(out, cap, "target/processor option — see man clang for %s.", f); return 1; }
    return 0;
}
int flags_explain(const char *flags, char *out, size_t cap) {
    size_t k = 0;
    int n = 0;
    if (cap) out[0] = 0;
    for (const char *p = flags; p && *p && k + 2 < cap;) {
        while (*p == ' ') p++;
        if (!*p) break;
        size_t l = strcspn(p, " ");
        char tok[160];
        snprintf(tok, sizeof(tok), "%.*s", (int)PAP_MIN(l, sizeof(tok) - 1), p);
        p += l;
        if ((!strcmp(tok, "-framework") || !strcmp(tok, "-isystem") || !strcmp(tok, "-include") || !strcmp(tok, "-o") || !strcmp(tok, "-x")) && *p) {
            while (*p == ' ') p++;
            size_t l2 = strcspn(p, " ");
            size_t tl = strlen(tok);
            snprintf(tok + tl, sizeof(tok) - tl, " %.*s", (int)PAP_MIN(l2, sizeof(tok) - tl - 2), p);
            p += l2;
        }
        char d[400];
        char *sp = strchr(tok, ' ');
        if (sp) *sp = 0;
        int ok = flag_doc(tok, d, sizeof(d));
        if (sp) *sp = ' ';
        k += (size_t)snprintf(out + k, cap - k, "%s%s — %s", n ? "\n" : "", tok, ok ? d : "not in Rosetta Stoned's list — see man clang");
        n++;
    }
    return n;
}
static const struct { const char *w, *doc; } KW[] = {
    { "auto", "C: a local variable with automatic storage (the default, so nobody writes it). C23 and C++: let the compiler infer the type from the initialiser." },
    { "break", "Leaves the innermost loop or switch at once." },
    { "case", "A label inside switch; execution continues into the next case unless you break." },
    { "char", "One byte. Signed on x86 and Apple arm64, unsigned on Linux on ARM — use int8_t/uint8_t when it matters." },
    { "const", "The object must not be modified through this name. const int *p is a pointer to read-only data, int *const p is a pointer that cannot move." },
    { "continue", "Skips to the next iteration of the innermost loop." },
    { "default", "The switch label taken when no case matches." },
    { "do", "do { … } while (cond); runs the body at least once." },
    { "double", "64-bit IEEE-754 floating point (15–17 significant digits)." },
    { "else", "The branch taken when the if condition is false." },
    { "enum", "Named integer constants. The underlying type is int unless C23/C++ gives it one: enum : uint8_t { A, B }." },
    { "extern", "Declares something defined in another file; no storage is reserved here." },
    { "float", "32-bit IEEE-754 floating point (about 7 significant digits)." },
    { "for", "for (init; condition; step) body — the condition is checked before every iteration." },
    { "goto", "Jumps to a label in the same function; mostly used for one cleanup path at the end." },
    { "if", "Runs the statement when the condition is not zero." },
    { "inline", "A hint to expand the function at the call site; in C, also lets the same definition appear in several files." },
    { "int", "The natural integer of the CPU, at least 16 bits — 32 bits on ARM and x86. Use int32_t when the size matters." },
    { "long", "At least 32 bits: 64 bits on macOS and Linux (LP64), 32 bits on Windows." },
    { "register", "An old hint to keep a variable in a CPU register; compilers ignore it, and you cannot take its address. Removed in C++17." },
    { "restrict", "Promises the compiler that this pointer is the only way to reach the data, so it can optimise loads and stores (as in memcpy)." },
    { "return", "Leaves the function, optionally with a value." },
    { "short", "At least 16 bits; 16 bits everywhere in practice." },
    { "signed", "The type can hold negative values (two's complement since C23)." },
    { "sizeof", "The size of a type or object in bytes, computed at compile time (except for VLAs). sizeof(array) / sizeof(array[0]) counts the elements." },
    { "static", "Inside a function: the variable keeps its value between calls (stored with the globals, not on the stack). At file level: visible only in this file." },
    { "struct", "Groups fields in declaration order; the compiler adds padding so each field is aligned. Hover a struct variable while debugging to see its layout." },
    { "switch", "Jumps to the case label equal to the value; often compiled to a jump table." },
    { "typedef", "Gives a type a new name: typedef struct { … } Point;" },
    { "union", "All fields share the same memory; the size is the largest field. Used to view the same bytes as different types." },
    { "unsigned", "No negative values; arithmetic wraps around modulo 2^n instead of overflowing." },
    { "void", "No value: a function that returns nothing, an empty parameter list (void), or void * — a pointer to anything." },
    { "volatile", "The value can change behind the compiler's back — memory shared with a device or changed by a signal handler — so every read and write really goes to memory. It does not make access atomic or thread-safe." },
    { "while", "Repeats the body while the condition is not zero; checked before each iteration." },
    { "_Bool", "C's boolean type (bool since C23, or with <stdbool.h>): 0 or 1, one byte." },
    { "bool", "true or false, one byte. A keyword in C++ and C23; <stdbool.h> before that." },
    { "_Atomic", "C11 atomic type: reads and writes are indivisible and safe between threads. See <stdatomic.h>." },
    { "_Alignas", "Forces a stricter alignment: _Alignas(16) uint8_t buf[64]; (alignas in C23 and C++)." },
    { "alignas", "Forces a stricter alignment for a variable or type, e.g. alignas(64) for cache lines or SIMD buffers." },
    { "_Alignof", "The alignment of a type in bytes (alignof in C23 and C++)." },
    { "alignof", "The alignment a type needs, in bytes." },
    { "_Noreturn", "The function never returns (abort, an endless main loop); lets the compiler skip the return path." },
    { "_Static_assert", "A compile-time check: _Static_assert(sizeof(Packet) == 8, \"wrong size\"); (static_assert in C23 and C++)." },
    { "static_assert", "A compile-time check that stops the build when the condition is false." },
    { "_Thread_local", "Each thread gets its own copy of the variable (thread_local in C23 and C++)." },
    { "thread_local", "Each thread gets its own copy of the variable." },
    { "typeof", "The type of an expression (GNU C, standard in C23): typeof(x) y = x;" },
    { "constexpr", "A value or function the compiler can evaluate at compile time (C++11, objects only in C23)." },
    { "nullptr", "The null pointer constant (C++11, C23); safer than NULL or 0." },
    { "uint8_t", "Exactly 8 bits, unsigned: 0 … 255. From <stdint.h>; the usual type for raw bytes." },
    { "int8_t", "Exactly 8 bits, signed: −128 … 127." },
    { "uint16_t", "Exactly 16 bits, unsigned: 0 … 65535." },
    { "int16_t", "Exactly 16 bits, signed: −32768 … 32767." },
    { "uint32_t", "Exactly 32 bits, unsigned: 0 … 4294967295." },
    { "int32_t", "Exactly 32 bits, signed: −2147483648 … 2147483647." },
    { "uint64_t", "Exactly 64 bits, unsigned." },
    { "int64_t", "Exactly 64 bits, signed." },
    { "size_t", "Unsigned type of sizes and indexes — what sizeof returns. 64 bits on macOS. Print it with %zu." },
    { "ssize_t", "Signed size: a byte count or −1 for an error (POSIX read/write)." },
    { "uintptr_t", "An unsigned integer wide enough to hold a pointer — for address arithmetic." },
    { "intptr_t", "A signed integer wide enough to hold a pointer." },
    { "ptrdiff_t", "The type of the difference between two pointers." },
    { "NULL", "The null pointer constant: a pointer that points nowhere. Dereferencing it crashes (SIGSEGV)." },
    { "class", "C++: like struct, but members are private by default." },
    { "namespace", "C++: groups names to avoid clashes, e.g. std::vector." },
    { "template", "C++: code generated for each type you use it with." },
    { "new", "C++: allocates and constructs an object on the heap; pair it with delete (or use std::unique_ptr)." },
    { "delete", "C++: destroys an object made with new and frees its memory." },
    { "virtual", "C++: the call is chosen at run time by the object's real type (through a vtable)." },
    { "this", "C++: a pointer to the object the member function was called on." },
};
int kw_doc(const char *w, char *out, size_t cap) {
    for (size_t i = 0; i < PAP_COUNTOF(KW); i++) {
        if (strcmp(KW[i].w, w)) continue;
        snprintf(out, cap, "%s", KW[i].doc);
        return 1;
    }
    return 0;
}
static FlagDoc *XF;
static int NXF, CAPXF;
static char *XBUF;
static const char *CHELP[PAP_COUNTOF(FD)];
static int curated(const char *f, const char *doc) {
    for (size_t i = 0; i < PAP_COUNTOF(FD); i++)
        if (!strcmp(FD[i].flag, f)) { if (doc && *doc && !CHELP[i]) CHELP[i] = doc; return 1; }
    return 0;
}
static int has_any(const char *s, const char *const *w, size_t n) {
    for (size_t i = 0; i < n; i++) if (strstr(s, w[i])) return 1;
    return 0;
}
static int foreign(const char *f, const char *doc) {
    static const char *const FW[] = { "objc", "ObjC", "cuda", "hip", "opencl", "sycl", "offload", "gpu", "hlsl", "dxc", "directx", "wasm", "riscv", "mips", "hexagon", "nvptx",
                                      "amdgpu", "loongarch", "ppc", "powerpc", "systemz", "sparc", "zos", "aix", "-fms-", "msvc", "xray", "-ffixed-", "-fcall-saved",
                                      "ptrauth", "module", "coroutine", "rtti", "-fdeps", "cxx", "c++", "openmp", "openacc", "apinotes", "swift", "-mfix-", "-mno-fix",
                                      "-msse", "-mavx", "-mmmx", "-mamx", "-m3dnow", "-mapx", "-mhvx", "-m16", "-m32", "-mx32", "-mtvos", "-mwatchos", "-mxros", "-mios",
                                      "-fgnu-runtime", "-fnext-runtime", "-fexperimental", "-fpch", "-emit-pch", "-fborland", "-fdelayed-template", "-fsized-dealloc",
                                      "-faligned-alloc", "-frelaxed-template", "-fapple-kext", "-fapple-link-rtlib", "fortran", "flang", "-fobjc", "-fconstexpr", "template",
                                      "virtual", "class", "ctad", "lambda", "exceptions", "concept", "deprecated-copy", "override", "-Wctor", "dtor", "constructor", "receiver", "method",
                                      "selector", "protocol", "property", "microsoft", "dll", "nsobject", "arc-", "-Wms", "interface", "autorelease", "retain", "constexpr",
                                      "consteval", "noexcept", "friend", "namespace", "dangling-gsl", "range-loop", "move", "rvalue", "reference", "non-pod", "reorder",
                                      "private-field", "member-function", "-Wios", "watchos", "tvos", "pre-c2x-compat", "pre-c23-compat", "c2x-ext", "c23-ext",
                                      "-Wcomplex-component-init", "header-guard", "ignored-availability", "-Wnsconsumed", "-Wnsreturns", "superclass", "-Wsuper",
                                      "-Wkeyword-compat", "-Wcl4", "vbase", "delete", "-Warc", "properties", "bridge", "ivar", "exception-spec", "implementation", "noescape", "reinterpret", "non-c-typedef", "-Wabstract", "-Wambiguous", "dynamic-class", "unsupported-cb", "-Wthis", "-Wsigned-enum-bitfield", "-Wauto-", "-Wgnu-auto-type", "-Wuser-defined", "-Wvexing-parse", "-Wdeduction", "-Wdeprecated-increment-bool", "-Wexport", "-Wdirect-", "-Wunguarded", "partial-availability", "-Wdeprecated-implementations", "-Wexplicit-ownership", "-Wfunction-def-in-objc", "-Wimplicit-atomic" };
    static const char *const DW[] = { "CUDA", "HIP", "OpenCL", "Objective-C", "SYCL", "OpenMP", "HLSL", "DirectX", "C++", "AMDGPU", "NVPTX", "RISC-V", "PowerPC",
                                      "SystemZ", "LoongArch", "Hexagon", "MIPS", "WebAssembly", "z/OS", "AIX", "Windows", "MSVC", "Microsoft", "Swift", "Fortran", "X86",
                                      "x86", "PS4", "PS5", "SPIR", "Vulkan", "AArch32", "Thumb", "ARMv7", "M68k", "Mach-O kernel", "precompiled header", "C++20", "module" };
    static const char *const KEEP[] = { "AArch64", "ARM", "Arm", "Darwin", "Apple", "macOS" };
    return has_any(f, FW, PAP_COUNTOF(FW)) || (doc && has_any(doc, DW, PAP_COUNTOF(DW)) && !has_any(doc, KEEP, PAP_COUNTOF(KEEP)));
}
static void xadd(const char *group, const char *flag, const char *doc) {
    if (curated(flag, strcmp(group, "Warning groups (clang)") ? doc : NULL) || foreign(flag, doc)) return;
    PAP_GROW(XF, CAPXF, NXF + 1);
    XF[NXF++] = (FlagDoc){ group, flag, doc };
}
static const char *opt_group(const char *f) {
    return !strncmp(f, "-W", 2) ? "Warnings (clang)" : !strncmp(f, "-f", 2) ? "Features and code generation (clang)" : !strncmp(f, "-m", 2) ? "Target and CPU (clang)"
         : !strncmp(f, "-g", 2) ? "Debug information (clang)" : !strncmp(f, "-O", 2) ? "Optimisation (clang)" : "Driver (clang)";
}
int flags_add_installed(const char *out) {
    if (XBUF || !out) return NXF;
    XBUF = xstrdup(out);
    char *diag = strstr(XBUF, "\n@@DIAG@@\n");
    if (diag) { *diag = 0; diag += 10; }
    char *pend = NULL;
    for (char *l = XBUF; l && *l; l = pend) {
        char *e = strchr(l, '\n');
        pend = e ? e + 1 : NULL;
        if (e) *e = 0;
        if (strncmp(l, "  -", 3)) continue;
        char *f = l + 2, *sep = strstr(f, "  ");
        const char *doc = "";
        if (sep) { *sep = 0; doc = sep + 2; while (*doc == ' ') doc++; }
        if (!*doc && pend && !strncmp(pend, "          ", 10)) {
            char *e2 = strchr(pend, '\n');
            if (e2) *e2 = 0;
            doc = pend;
            while (*doc == ' ') doc++;
            pend = e2 ? e2 + 1 : NULL;
        }
        xadd(opt_group(f), f, doc);
    }
    for (char *l = diag; l && *l; l = pend) {
        char *e = strchr(l, '\n');
        pend = e ? e + 1 : NULL;
        if (e) *e = 0;
        while (*l == ' ') l++;
        if (strncmp(l, "-W", 2) || !strncmp(l, "-Wno-", 5) || !l[2]) continue;
        xadd("Warning groups (clang)", l, "turns this clang warning group on; the -Wno- form turns it off");
    }
    return NXF;
}
int flags_installed(void) { return XBUF != NULL; }
int flag_count(void) { return (int)PAP_COUNTOF(FD) + NXF; }
const char *flag_clang_help(int i) {
    int nf = (int)PAP_COUNTOF(FD);
    return i < 0 || i >= nf + NXF ? NULL : i < nf ? CHELP[i] : strcmp(XF[i - nf].group, "Warning groups (clang)") ? XF[i - nf].doc : NULL;
}
const char *flag_at(int i, const char **group, const char **doc) {
    int nf = (int)PAP_COUNTOF(FD);
    if (i < 0 || i >= nf + NXF) return NULL;
    const FlagDoc *f = i < nf ? &FD[i] : &XF[i - nf];
    if (group) *group = f->group;
    if (doc) *doc = f->doc;
    return f->flag;
}
static const struct { const char *m, *doc; } ASMD[] = {
    { "mov", "copy a value into a register (arm64: mov x0, x1 · x86: mov dst, src)" }, { "movz", "arm64: set a register to a 16-bit constant, zeroing the rest" },
    { "movk", "arm64: put a 16-bit constant into part of a register, keeping the other bits — builds large constants" },
    { "movn", "arm64: set a register to the inverted 16-bit constant" }, { "ldr", "arm64: load a value from memory into a register" },
    { "ldur", "arm64: load from memory at a small unscaled offset (often a local variable on the stack)" }, { "ldrb", "arm64: load one byte, zero-extended" },
    { "ldrh", "arm64: load two bytes, zero-extended" }, { "ldrsb", "arm64: load one byte, sign-extended" }, { "ldrsh", "arm64: load two bytes, sign-extended" },
    { "ldrsw", "arm64: load 32 bits and sign-extend them to 64" }, { "str", "arm64: store a register to memory" },
    { "stur", "arm64: store to memory at a small unscaled offset (often a local variable on the stack)" }, { "strb", "arm64: store the low byte of a register" },
    { "strh", "arm64: store the low two bytes of a register" }, { "stp", "arm64: store a pair of registers — the function prologue saves x29 (frame pointer) and x30 (return address) this way" },
    { "ldp", "arm64: load a pair of registers — the epilogue restores x29 and x30 this way" },
    { "add", "add (arm64: add x0, x1, x2 → x0 = x1 + x2 · x86: add dst, src → dst += src)" },
    { "sub", "subtract (arm64: sub sp, sp, #16 reserves 16 bytes of stack · x86: sub dst, src → dst -= src)" },
    { "adds", "arm64: add and set the condition flags" }, { "subs", "arm64: subtract and set the condition flags (cmp is subs that discards the result)" },
    { "mul", "multiply (the low half of the product)" }, { "madd", "arm64: multiply and add — d = a * b + c" }, { "msub", "arm64: multiply and subtract — d = c - a * b (used for %)" },
    { "smull", "arm64: 32 × 32 → 64-bit signed multiply" }, { "umull", "arm64: 32 × 32 → 64-bit unsigned multiply" },
    { "sdiv", "arm64: signed divide (rounds toward zero; there is no remainder instruction)" }, { "udiv", "arm64: unsigned divide" },
    { "and", "bitwise AND" }, { "orr", "arm64: bitwise OR" }, { "eor", "arm64: bitwise exclusive OR" }, { "mvn", "arm64: bitwise NOT" },
    { "lsl", "arm64: shift left" }, { "lsr", "arm64: logical shift right (fills with zeros)" }, { "asr", "arm64: arithmetic shift right (keeps the sign)" },
    { "cmp", "compare two values and set the flags for the following conditional branch or select" }, { "cmn", "arm64: compare with the negated value" },
    { "tst", "arm64: AND two values only to set the flags" }, { "b", "arm64: branch (jump) — b.eq b.ne b.lt b.ge b.le b.gt b.lo b.hs … jump only if the condition holds" },
    { "bl", "arm64: call a function — branch and save the return address in x30" }, { "blr", "arm64: call a function through a register (function pointer)" },
    { "br", "arm64: jump to the address in a register" }, { "ret", "return from the function (arm64: to the address in x30)" },
    { "cbz", "arm64: branch if the register is zero" }, { "cbnz", "arm64: branch if the register is not zero" },
    { "tbz", "arm64: branch if a given bit is zero" }, { "tbnz", "arm64: branch if a given bit is one" },
    { "csel", "arm64: conditional select — d = cond ? a : b, with no branch" }, { "cset", "arm64: set to 1 if the condition holds, otherwise 0" },
    { "csinc", "arm64: conditional select-increment — d = cond ? a : b + 1" }, { "adrp", "arm64: address of the 4 KB page that holds a symbol (paired with add or ldr for the low bits)" },
    { "adr", "arm64: address of a nearby label" }, { "sxtw", "arm64: sign-extend 32 bits to 64" }, { "sxtb", "arm64: sign-extend a byte" }, { "uxtb", "arm64: zero-extend a byte" },
    { "uxth", "arm64: zero-extend two bytes" }, { "fmov", "arm64: move a floating-point value or constant" }, { "fadd", "floating-point add" },
    { "fsub", "floating-point subtract" }, { "fmul", "floating-point multiply" }, { "fdiv", "floating-point divide" }, { "fcmp", "arm64: compare floating-point values" },
    { "scvtf", "arm64: convert a signed integer to floating point" }, { "ucvtf", "arm64: convert an unsigned integer to floating point" },
    { "fcvtzs", "arm64: convert floating point to a signed integer, rounding toward zero (a C cast)" }, { "fcvt", "arm64: convert between float and double" },
    { "nop", "no operation (padding or alignment)" }, { "svc", "arm64: system call into the kernel" }, { "brk", "arm64: breakpoint trap (used by __builtin_trap and failed checks)" },
    { "lea", "x86: load effective address — computes an address (or a + b*k arithmetic) without reading memory" },
    { "push", "x86: push onto the stack (rsp -= 8, store)" }, { "pop", "x86: pop from the stack (load, rsp += 8)" },
    { "imul", "x86: signed multiply" }, { "idiv", "x86: signed divide of rdx:rax — quotient in rax, remainder in rdx" }, { "div", "x86: unsigned divide of rdx:rax" },
    { "cltd", "x86: sign-extend eax into edx before idiv (cdq)" }, { "cqto", "x86: sign-extend rax into rdx before idiv (cqo)" }, { "cltq", "x86: sign-extend eax to rax (cdqe)" },
    { "xor", "x86: bitwise exclusive OR — xor eax, eax is the fast way to set a register to 0" }, { "or", "x86: bitwise OR" }, { "not", "x86: bitwise NOT" },
    { "neg", "negate (two's complement)" }, { "shl", "x86: shift left" }, { "sal", "x86: shift left" }, { "shr", "x86: logical shift right" }, { "sar", "x86: arithmetic shift right" },
    { "test", "x86: AND two values only to set the flags (test eax, eax checks for zero)" }, { "jmp", "x86: jump" }, { "je", "x86: jump if equal (zero flag set)" },
    { "jne", "x86: jump if not equal" }, { "jl", "x86: jump if less (signed)" }, { "jle", "x86: jump if less or equal (signed)" }, { "jg", "x86: jump if greater (signed)" },
    { "jge", "x86: jump if greater or equal (signed)" }, { "jb", "x86: jump if below (unsigned)" }, { "ja", "x86: jump if above (unsigned)" }, { "jae", "x86: jump if above or equal (unsigned)" },
    { "jbe", "x86: jump if below or equal (unsigned)" }, { "call", "x86: call a function — push the return address and jump" }, { "retq", "x86: return from the function" },
    { "leave", "x86: undo the stack frame (mov rsp, rbp; pop rbp)" }, { "movzbl", "x86: load a byte and zero-extend it (movzx)" }, { "movzx", "x86: move and zero-extend" },
    { "movsx", "x86: move and sign-extend" }, { "movslq", "x86: sign-extend 32 bits to 64 (movsxd)" }, { "movsbl", "x86: load a byte and sign-extend it" },
    { "movss", "x86: move a float" }, { "movsd", "x86: move a double" }, { "addss", "x86: add floats" }, { "addsd", "x86: add doubles" }, { "mulsd", "x86: multiply doubles" },
    { "divsd", "x86: divide doubles" }, { "cvtsi2sd", "x86: convert an integer to double" }, { "cvttsd2si", "x86: convert a double to an integer, truncating (a C cast)" },
    { "cmov", "x86: conditional move — cmovl cmovg cmove … copy only if the condition holds, with no branch" },
    { "set", "x86: set a byte to 1 if the condition holds — sete setl setg …" },
};
int asm_doc(const char *m, char *out, size_t cap) {
    char w[24];
    snprintf(w, sizeof(w), "%s", m);
    for (int pass = 0; pass < 3; pass++) {
        for (size_t i = 0; i < PAP_COUNTOF(ASMD); i++) {
            if (strcmp(ASMD[i].m, w)) continue;
            snprintf(out, cap, "%s", ASMD[i].doc);
            return 1;
        }
        size_t n = strlen(w);
        if (pass == 0 && n > 2 && strchr("bwlq", w[n - 1])) w[n - 1] = 0;
        else if (pass <= 1) {
            snprintf(w, sizeof(w), "%s", m);
            char *dot = strchr(w, '.');
            if (dot) *dot = 0;
            else if (!strncmp(w, "cmov", 4)) w[4] = 0;
            else if (!strncmp(w, "set", 3) && n > 3) w[3] = 0;
            else if (w[0] == 'j' && n > 1) return 0;
        }
    }
    return 0;
}
