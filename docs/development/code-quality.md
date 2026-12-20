# Code quality: warnings, formatting, static analysis

Three tools enforce the rules automatically. All three must be clean before a task counts as done (PLAN.md, Definition of done).

## Compiler warnings, as errors

[cmake/AnoesisCompiler.cmake](../../cmake/AnoesisCompiler.cmake) (`anoesis_set_warnings`) applies these flags:

| Compiler | Flags |
|---|---|
| Apple Clang and GCC | `-Wall -Wextra -Wpedantic -Wfloat-equal -Wconversion -Wsign-conversion -Wshadow -Werror` |
| MSVC | `/W4 /WX /permissive- /wd4459` (`/W4` already covers the conversion and shadowing warnings) |
| `libs/dsp` only (Clang and GCC) | `-Wdouble-promotion -Wswitch-enum` as well |

The numeric warnings (`-Wfloat-equal`, `-Wconversion`, `-Wsign-conversion`) matter most in DSP code, where a silent `double` → `float` or `float` → `int` narrowing is a real bug. `-Wdouble-promotion` applies to `libs/dsp` alone: on a Cortex-M4F, which has a single-precision FPU, every implicit `float` → `double` promotion becomes a slow software operation. Tests are exempt because Catch2's matchers take `double`. `-Wswitch-enum` (M1.9 task 1) makes a switch over an enum name every enumerator even when it has a `default:`. JUCE's recommended warnings include it, so `libs/dsp`'s headers must pass it once the plugin includes the engine, and it catches a Phase 2 row (a waveform, a filter, a source) that a `default:` would swallow. `effects_stage.cpp` and `synth.cpp` are exempt: their switches dispatch one group of the 115 `engine::Param`s each, every parameter of the group has its own `case`, and `default:` means only "not this group" ([parameters.md](../interop/parameters.md#the-decision)). [libs/dsp/src/public_headers.cpp](../../libs/dsp/src/public_headers.cpp) includes every public header, so header-only code is compiled under the library's flags too. Add each new public header there.

Targets that compile JUCE also get `juce::juce_recommended_warning_flags`. These add, among others, `-Wshadow-all` and further checks on top of the list above.

The flags are set **per target, never globally**, so JUCE's and Catch2's own internal targets keep their own settings. JUCE module *sources* compiled into our targets do get our flags. As of JUCE 9.0.5 they compile cleanly under all of them with Apple Clang. With GCC they do not compile cleanly under `-Wconversion`, which JUCE's own GCC flag set leaves out: GCC's version also flags `int` → `char`/`uint8_t` in shifts and masks and `int` → `float` in arithmetic. So on GCC only, JUCE is contained in two places, both found by the first Version CI run (v0.1.0):

- **JUCE's compilation units** (`external/JUCE/modules/*/*.cpp` and `*.c`) get `-Wno-conversion` as a per-source option (`_anoesis_exempt_juce_units_from_gcc_conversion` in [cmake/AnoesisJuce.cmake](../../cmake/AnoesisJuce.cmake)). Every other flag still applies to them.
- **JUCE's headers**, which our own sources include, are system headers: `add_subdirectory(external/JUCE ... SYSTEM)` in [CMakeLists.txt](../../CMakeLists.txt) turns JUCE's include directories into `-isystem`. GCC skips every warning located in a system header, including warnings in JUCE templates that our code instantiates. A per-source flag can't do this, because the warning fires in our translation units.

Our own sources keep `-Wconversion` and every other flag on GCC, with one exception: `-Wno-missing-field-initializers`. GCC's version of that warning also covers a field left out of a designated initializer, which the language value-initializes; Clang's covers only positional lists, and keeps doing so on every commit ([why](../plugin/platforms-and-window.md#the-first-version-run)). Because JUCE's recommended warnings name it and come later on the command line, it is taken out of their list on GCC too ([AnoesisJuce.cmake](../../cmake/AnoesisJuce.cmake)). On Apple Clang, which runs on every commit, none of this applies: JUCE's units and headers are held to the full set. If a JUCE upgrade breaks something else, report it upstream and contain the problem the same way, narrowly and on JUCE's code only. Don't weaken the flags for our own code.

On MSVC, `/wd4459` turns off one shadowing warning, "declaration hides global declaration". MSVC checks a template where it is instantiated, against every namespace-scope name the source file has declared, in any namespace, so a library template's local `rate` clashes with a test's own `rate` in a namespace the template can't see. C4456-8 (a local that hides a local, a parameter or a member) stay on, as does `-Wshadow` on GCC and Clang ([the sixth version run](../plugin/platforms-and-window.md#the-sixth-version-run)).

## Formatting: clang-format 23

- Config: [.clang-format](../../.clang-format). The style is LLVM-based with 4-space indents, Allman braces, and 120 columns.
- `tools/format.sh` formats every project file in place. `tools/format.sh --check` only reports, and exits 1 if anything needs formatting.
- Only `libs/`, `plugin/`, and `tests/` are formatted. `external/` never is.
- **The version is pinned to 23.x.** Different clang-format majors format the same code differently, so a mismatch would make CI and laptops disagree. The script refuses any other major. CI installs exactly `clang-format==23.1.5` from PyPI, and Homebrew's `llvm` gives the same version on macOS.

## Static analysis: clang-tidy 23

- Config: [.clang-tidy](../../.clang-tidy). It is based on the C++ Core Guidelines (`cppcoreguidelines-*`) plus `bugprone`, `clang-analyzer`, `modernize`, `performance`, `portability`, `readability`, and `misc`. Every finding is an error.
- Each disabled check has its reason written in the config. Two folders narrow it further:
  - [tests/.clang-tidy](../../tests/.clang-tidy) turns off two checks that fire only inside Catch2's macros.
  - `libs/{gui,interop}/.clang-tidy` allow the `#include "x.cpp"` pattern that the JUCE module format requires.
- Naming is enforced through `readability-identifier-naming`:
  - types: `CamelCase`
  - functions, variables, and members: `camelBack`
  - namespaces: `lower_case`
  - files: `snake_case.hpp/.cpp`

  This matches JUCE's naming, so plugin code reads consistently.
- Run it after a build. Some include paths are generated during the build.
- [tools/tidy.sh](../../tools/tidy.sh) analyses only the project's own sources, each once. JUCE passes the plugin's identity to the targets it builds as `-DJucePlugin_*` command-line macros, and clang-tidy checks those as if we had written them. The placeholder bundle ID, `com.example.brutalis-dev`, reads as a subtraction and trips `bugprone-macro-parentheses`. So the script skips the plugin's shared-code target, whose sources `brutalis_plugin_tests` analyses without the macros, and takes every `-DJucePlugin_*` out of the commands it does analyse, such as those of the VST3 and AU entry-point shims. The local gate uses the real identity, which has no `-`; only CI sees the placeholder, so a change here is checked with a copy of the compilation database that has the placeholder in it.

  ```sh
  cmake --workflow --preset debug
  tools/tidy.sh build/debug
  ```

- To suppress a single finding, use `// NOLINT(check-name)` and give the reason on the same line or the line above. For example, JUCE's `createEditor()` must return an owning raw pointer: [plugin/source/plugin_processor.cpp](../../plugin/source/plugin_processor.cpp).

## Git hooks

Run `tools/install-hooks.sh` once per clone. It points `core.hooksPath` at [tools/hooks/](../../tools/hooks/):

- **pre-commit:** blocks staged changes that contain a private identity value, and staged C++ files that aren't formatted.
- **commit-msg:** blocks commit messages that contain a private identity value.

The hooks are fast and cover only formatting and identity leaks. Before committing, run `tools/check.sh`: it builds, tests, and tidies too. Version CI repeats the same checks on `vX.Y.0` tags.
