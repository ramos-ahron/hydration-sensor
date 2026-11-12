# Enum names for the log stay in common/enum_to_string

All `<name>_to_string()` functions stay in `common/enum_to_string`, and they do not move to the modules that own the enums (architecture review 04-verdict, row 17).
Each function is a `switch` with no `default:`, so `-Wswitch` with `CONFIG_COMPILER_WARNINGS_AS_ERRORS=y` stops the build when an enum value has no name.
Thus the second edit for a new enum value cannot be forgotten.
One Kconfig option (`CONFIG_FSM_ENUM_STRINGS`) removes every name from the image, and `.coding-standards.md` section 5 requires this design.
The move would cost about 250 changed lines and a change to the standard, and a new enum value would still need two edits, only in one folder instead of two.

Revisit this decision if a module must build without `common`, for example as a separate library.
