# Comments and documentation

- Source files have no comments.
  This covers C and header files, devicetree overlays, Python, CMake, Kconfig, `.conf`, YAML, shell, PowerShell, the Dockerfile, `.clang-tidy`, `.shellcheckrc` and the other tracked source files.
- The one exception is the `help` text of a Kconfig option, which menuconfig shows to the user.
- Put a fact that the code can show into the code: a name with its unit, a type, an enum value written as an expression, a `BUILD_ASSERT`, a test or a CI check.
- Put a reason that the code cannot show into the message of the commit that makes the change, where `git log -S` and `git blame` find it.
  This includes hardware facts (with a reference to the datasheet, errata or nRF docs) and accepted trade-offs.
- A rule that later changes must follow (a thread rule, a driver contract) goes into a file in `.claude/rules/`.
- The repository has no ADRs. When a skill says to write an ADR, use the commit message or a rule file instead.
- Put open work into a GitHub issue, not a TODO.
  A stub (for example `fsm_stub()`) has an issue that says what replaces it.
- `firmware/tools/comment_ratchet.py` runs in CI and fails when a file has more comments than `firmware/tools/comment_baseline.json` allows.
  It also fails when a file has fewer, so run `--update` after you delete a comment.
  The baseline never goes up.
- The `after_edit.py` hook reports a comment as soon as an edit adds one.
- To review comments that remain or come back, use the `/delete-comment` skill.
