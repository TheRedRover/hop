# Repository Guidelines

## Changes

- Make one small, independently reviewable change at a time.
- Write code, comments, documentation and commit messages in English.

## Commit messages

Use Conventional Commits with a short imperative English subject. Use an optional component scope, as in `feat(daemon): read the device ID` or `fix: reject duplicate fields`.
Use `feat` for features, `fix` for bugs, `refactor` for behaviour-preserving changes, and `test`, `docs`, `build`, `ci` or `chore` for supporting work.

Add a commit body when the motivation, trade-offs or compatibility impact would
be hard to infer from the diff. Explain why the change was needed and what
constraints shaped it. Mention relevant verification when it helps reviewers.
Leave a blank line after the subject and wrap the body at about 72 characters.
A subject alone is enough for straightforward changes.

## C++20

- Follow `.clang-format`. Indent with four spaces and never use tabs. Keep opening braces on the same line and always brace control flow. Limit lines to 100 columns.
- Use `PascalCase` for types and `snake_case` for functions, methods, variables and files. Prefix private data members with `m_`, as in `m_device_id`. Keep external API names unchanged.
- Use `UPPER_SNAKE_CASE` for namespace-scope constants, such as `DEVICE_ID_LENGTH`.
- Use `inline constexpr std::string_view` for namespace-scope string constants unless an API requires a null-terminated C string.
- Use classic include guards derived from the repository-relative path, such as `HOP_DAEMON_SRC_BLE_ADVERTISEMENT_HPP` for `daemon/src/ble_advertisement.hpp`.
- Use RAII for owned resources. Return errors explicitly and avoid throwing exceptions. Check negative sd-bus return values and include the failed operation in diagnostics.
- Never log Wi-Fi passwords, setup secrets or session keys.

Use `PascalCase` for C++ enum values. In CDDL, use `lower-kebab-case` for types and `UPPER-KEBAB-CASE` for constants.

## Doxygen

Document types, functions and methods with a short English `/** ... */` comment above the declaration. Prefer one sentence. Add `@param` or `@return` only when the contract needs clarification. If a comment uses `@param` or `@return`, document every parameter and the return value. Skip the comment on a defaulted comparison: `= default` already says what it does.

Explain the reason in the comment itself. Write other comments with `//`, such as notes on private members, file-local constants or steps inside a function. Document enum values and the fields of small structs with a short trailing `///<` comment, so the declarations stay together.

## Local checks

Activate the zcbor environment from the README with `. .local/cddl/bin/activate`.
Build everything with `cmake -S . -B build -DHOP_BUILD_LINUX_CONFIGURATOR=ON && cmake --build build`.
Without the option, the configurator, its tests and the end-to-end tests are left out.
Run the tests with `ctest --test-dir build`.
Check formatting with `git ls-files '*.cpp' '*.hpp' | xargs clang-format --dry-run --Werror`.
Lint the files you changed with `clang-tidy -p build <file>...`.
