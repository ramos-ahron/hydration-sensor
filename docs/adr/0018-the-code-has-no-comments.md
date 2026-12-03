# The code has no comments

Source files in this repository have no comments.
A reason that a reader cannot see in the code goes into an ADR in `docs/adr/`.
A fact that the code can show goes into a name, a type, a test or a build check.
Open work goes into a GitHub issue, and not into a TODO.

We decided this after a review of every comment in the code.
Of 591 comment blocks (666 comments), 458 repeated the code, 10 let unfinished or hacky code through, 2 were out of date, and 121 held a reason.
The reasons were spread across 40 files.
When issue #24 restored 33 of them, 10 needed a correction first, because the code had changed and the comments had not.
An ADR collects the reasons for one decision in one place, and a change to the decision changes one file.

The rule has one exception: the `help` text of a Kconfig option.
menuconfig shows it to the user, and `.coding-standards.md` section 10 requires it.

`firmware/tools/comment_ratchet.py` counts the comments in each tracked source file, and CI runs it.
The check fails when a file has more comments than `firmware/tools/comment_baseline.json` allows.
It also fails when a file has fewer, so that each removal also lowers the baseline.
The baseline can only go down: `--update` refuses a count that is higher than the baseline.
In a YAML file, a `#` after a space is a comment also in a `run:` block, because there it is a shell comment.
The `/delete-comment` skill (`.claude/skills/delete-comment/SKILL.md`) repeats the review for comments that remain or come back.

Revisit this decision if a tool must read a comment, for example a license header or an API document that people outside the repository use.
