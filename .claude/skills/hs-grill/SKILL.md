---
name: hs-grill
description: Use before building a Medium or larger task in this repo, or when the user says grill, grill me, or wants a plan stress-tested. Interviews the user in rounds over a tree of decisions, each with a recommended answer, then challenges the scope, and waits for confirmation before any edit.
---

# Grill the plan

Interview the user until you both understand the task the same way.
Map it as a tree of decisions: every decision opens the decisions that depend on it.

## Before the first round

Read `GLOSSARY.md` and the rule files in `.claude/rules/` for the paths the task touches.
Use the glossary's words in every question, and not the synonyms it lists under _Avoid_.

## Rounds

The frontier is every decision whose prerequisites are settled.
Ask the whole frontier in one round, number each question, and give your recommended answer.
Word each question so that "yes" accepts the recommendation.

```
❓ **Q1** - **<title>**: <question, with the options when there are several>

➡️ <recommended answer and the reason>
```

Wait for the answers, then compute the new frontier.
A question that depends on another open question in the same round goes to a later round.

Finding facts is your job, never the user's.
When a question needs a fact (a file, a caller, an SDK behaviour, a measurement in `docs/OPERATIONS.md`), start a sub-agent with a fresh context to find it.
Ask the rest of the frontier while it runs; only the questions that depend on that fact wait.
Decisions are the user's: put each one to them.

## Last round: challenge the scope

When the tree is settled, check the plan before you call it done:

1. What already solves each part: this repo, Zephyr, NCS, or a build check (the `ponytail` ladder)?
2. What is the smallest change that meets the goal? Move what can wait to "Not in scope".
3. Count the files the plan changes and the modules it adds.
   At 8 or more files, or 2 or more new modules, propose a smaller arrangement and ask.
4. If the plan adds a module or a public header, sketch a second, different shape (another owner for the state, another split) and pick the one that hides more behind a smaller interface.
   Check the pick for these flags, each with a file or symbol:
   - a shallow module: a large interface over little logic
   - one decision (a layout, a policy, a unit) in more than one module
   - modules split by the order things run instead of by what they own
   - a function that only passes its arguments on
   - two modules that write the same state
   - two ways to do one task
   - internals that another module can include
   - a list kept by hand in two places

Put the scope questions to the user as one more round.

## Finish

The session is done when the frontier is empty and nothing is silently assumed.
Summarize the result: the goal, each decision, the tier, the check that proves the work is done, and what is not in scope.
Do not edit anything until the user confirms the summary.

Afterwards, put each decision where it lasts: a reason in the commit message, a rule that later changes must follow in `.claude/rules/` (ask first), and a new term in `GLOSSARY.md`.
The repository has no ADRs.
