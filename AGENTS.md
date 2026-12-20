# Repository Guidelines

## Review workflow

- Make one small, independently reviewable change at a time. Explain new APIs in Russian and pause for review before adding the next feature.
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

Document types, functions and methods with a short English `/** ... */` comment above the declaration. Prefer one sentence. Add `@param` or `@return` only when the contract needs clarification.

Explain the reason in the comment itself. Do not cite design sections or plan steps, such as D3 or A.4.

## Local checks

Build with `cmake -S . -B build && cmake --build build`.
Check formatting with `clang-format --dry-run --Werror daemon/src/main.cpp`.
