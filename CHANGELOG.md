# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- New operators:
  - Modulo operator (`%`)
  - Logical and operator (`&&`)
  - Logical or operator (`||`)
  - Logical negation operator (`!`)
- Compound assignments:
  - `+=`
  - `-=`
  - `*=`
  - `/=`
  - `%=`
- Integer literals can now be specified in binary and hexadecimal format (hexadecimal literals support both lower and upper case letters)
> ```
>   i32 x = 42
>   i32 y = 0b101010
>   i32 z = 0x2a      # 0x2A is also valid
> ```
- Integer and float literals can now contain underscores (for better readability)

### Changed

- Functions can no longer be shadowed by a variable inside of a function
- Only functions declared as `extern` can be variadic
- Diagnostic messages for cmd options (unknown option, missing value, etc.) are now collected instead of terminating the program after the first one
- Improved diagnostic messages for input file reading
- Improved diagnostic messages for ambiguous symbol
- Improved diagnostic messages for missing return statements
- Improved diagnostic messages for unexpected tokens after a return statement. The tradeoff is that return statements in the middle of a code block are no longer possible in functions that return `void`
> ```
> # Something like this was previously possible, but is no longer possible because the return will try to parse the following 'if' as the return value
> void foo (bool condition)
>   printf("Entering foo")
>   return
>   if (condition)
>     ...
>   end
> end
> ```
- Float literals can no longer end with a dot

### Fixed

- Crashes because of missing error handling for function calls with mismatching argument counts
- Compile errors when encountering a duplicate input file
- Compile errors when emitting object code for files without a `module` statement
- Linking errors when using `C` math functions
- Topmost parent module not being imported implicitely (e. g. module `foo::bar::baz` would previously only import `foo::bar` implicitely and not `foo`)
- Function calls with explicit module paths not searching submodules of own module
- Wrong "Unknown module '...'" diagnostic when an unknown function was called with a fully qualified module path (e. g. `foo::bar::baz()` would report "Unknown module 'foo::bar'" if `baz()` didn't exist in the module")
- Unknown module and ambiguous module diagnostics highlighting the wrong source code
- Unexpected token diagnostics in module identifiers highlighting the wrong source code
- Functions sometimes reporting unwanted subsequent diagnostics
- Lexing float literals not reporting a diagnostic when the literal contained multiple dots
- Variadic arguments of type `f32` are now correctly promoted to type `f64` (this is required)
- Condition for printing a `CallExpression` with an explicit module path being the wrong way round
- Wrong assertion when resolving a variable definition

## [0.3.0] - 2026-09-23

### Added

- Module system
  - Functions are grouped into modules
  - Every file can be part of one module
  - Modules can be split across multiple files
  - Functions from other modules can either be called by using the explicit module name or by importing the module
  - Read the [full docs](./docs/language_overview.md#5-module-system) for more information
- Diagnostic if there are multiple main methods

### Changed

- Values of the `-a` option are now separated by spaces instead of commas
- Improved formatting of help (`-h` option)

### Fixed

- For loops only executing the first iteration (because they increased the loop variable by the end value instead of the step value)
- Parsing an `if` statement skipping the first token of the first statement in the `if` body when the `if` condition was not followed by a `)`, which lead to wrong diagnostics
- Misaligned line numbers in multiline diagnostics that span across line numbers with different digit counts
- Diagnostics printing UTF-8 characters as '�'
- Diagnostic pointing at the type instead of the variable identifier in a for loop if a variable with that identifier already exists
- Trim trailing newlines when printing string literal during ast printing
- Assertions sometimes not printing their messages
- Wrong assertion when printing a `MathematicalNegationExpression` during ast printing
- Wrong assertion in `elseif` parsing
- Wrong assertion about llvm terminator in `void` function

## [0.2.0] - 2026-09-09

### Added

- Unsigned integer types (`u8`, `u16`, `u32` and `u64`)

### Changed

- Lowered memory usage by caching files after the first load to avoid multiple loads during diagnostic printing
- Diagnostics can span across multiple lines now
- Diagnostics for mathematical negations now include the minus sign

### Fixed

- Redundant casts reporting the wrong diagnostic
- Float casts being the wrong way round
- Diagnostics including literals printing the id of the literal instead of the actual literal
- Diagnostic of invalid mathematical negation printing the minus sign instead of the expression to negate

## [0.1.0] - 2026-09-03

### Added

- Block scopes for `if`, `elseif`, `else` and `for` statements
- Variadic functions (this feature is incomplete and only intended for compatibility with `C` code (there currently is no way to access the variadic arguments inside of a function))
- Options for different optimization levels:
  - `-O 0`: (Almost) no optimization
  - `-O 1`: Optimize quickly without destroying debuggability
  - `-O 2`: (Default value) Optimize for fast execution as much as possible without triggering significant incremental compile time or code size growth
  - `-O 3`: Optimize for fast execution as much as possible no matter the compilation cost
  - `-O s`: Similar to `-O 2` but tries to optimize for small code size instead of fast execution
  - `-O z`: A very specialized mode that will optimize for code size at any and all costs

### Changed

- The `-v` option now prints the current version of the compiler instead of enabling verbose logging
- The `-a` option now accepts `.c` files instead of `.cpp` files
- Diagnostics are now collected and printed in their entirety at a specific point instead of terminating after the first diagnostic
- Improved diagnostic messages
- Functions can now be called before they are defined
- Strings are now interned during the compilation to lower memory usage and increase performance

### Removed

- `tmap` type
- All `string` operations (concatenation, comparison and casting to `string`)
- Garbage collection for dynamically allocated strings (because they don't exist anymore)
  - This also removed the dependency on `libgc`
- The custom runtime
  - This also removed the dependency on `xxd`
- Verbose logging (previous usage of the `-v` option)
- The technical documentation
- The easter eggs :')

### Fixed

- Linking the project with LLVM if LLVM is installed as multiple libraries instead of a single one (this mainly applies to Windows... I think)
- The compiler now checks if dependencies are installed before starting the compilation to avoid crashes at the end of the compilation (specifically when calling `clang` to link the final executable)

### Security

- Linking the executable is no longer vulnerable to shell injections

## [university-submission] - 2025-08-25

### Added

- Compilation of a single `.kpl` file as well as additional `.cpp` or `.o` files into a single executable
- Printing of a diagnostic if the compilation fails
- Basic types:
  - `void` type
  - `bool` type
  - `string` type
  - Integer types (`i8`, `i16`, `i32` and `i64`)
  - Floating point types (`f32` and `f64`)
  - `tmap` type (a struct with a field for each of the other types)
- Casting between types
- Basic operators:
  - `+`, `-`, `*`, `/`, `<`, `>`, `==`, `!=`, `<=`, `>=`
- Garbage collection for dynamically allocated strings created through concatenation (via `libgc`)
- Functions, `extern` functions and function calls
- Local variables inside of functions
- `if`, `elseif`, `else` and `for` statements for control flow
- Custom runtime with the following functions:
  - `error(string s)`
  - `print(string s)`
  - `pause()`
- Docs containing:
  - The installation process
  - A language overview
  - A technical documentation
  - Known issues
- A license for the source code
