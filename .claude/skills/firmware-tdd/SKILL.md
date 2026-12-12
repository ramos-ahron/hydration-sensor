---
name: firmware-tdd
description: Test-driven development for this firmware, test list first. Use when a change needs new or changed tests, when the user asks for TDD, red-green, a test plan, or tests for an issue's acceptance criteria. It finds the tests that already cover each criterion, writes a test list in the delivery.md format, and stops for an OK before it writes any test.
---

# Test-driven development, test list first

TDD is the red-green loop.
In this repo it starts with a test list that the orchestrator (the user, or the agent that called you) approves.
You write no test until the orchestrator passes back OK.

Read `GLOSSARY.md` first, so test names use the project's words, and read `.claude/rules/testing.md`.

## Phase 1: the test list

1. **List the criteria.** Take them from the issue's acceptance criteria, or from the behaviour the change must have. Number them.
2. **Search for existing coverage first.** For each criterion, search `firmware/tests/*/src/` before you plan anything:
   `git grep -n` for the functions, events, states, errno values and Kconfig options the criterion names, and read the `ZTEST(...)` cases that hit.
   A criterion that a test already covers needs no new test. Say which test covers it, with `file:line`, and what that test asserts.
3. **Extend before you add.** For each test you would add, find the closest existing test: the one in the same suite that already sets up the case (same fakes, same state, same inputs).
   Extend that test when it already sets up the case and one more assertion or one more step covers the criterion.
   A new test names the closest existing test and says why it cannot be extended, for example: it would need a different setup, it would assert two behaviours, or its name would stop being true.
4. **Pick the layer.** For each test, say which layer runs it and what that layer catches and misses (see [delivery.md](delivery.md)).
5. **Write the test list** in the format of [delivery.md](delivery.md): existing tests, layers (catches / misses), new tests, left out, questions.
6. **Stop and report the list.** Do not write, edit or run a test yet. Wait for the orchestrator to pass back OK, or changes to the list.

## Phase 2: the loop, after OK

Work one test at a time, in the order of the approved list.

- **Characterization first.** When a change alters behaviour, the first commit pins today's behaviour and passes on unchanged `src/`. The fix commit then changes only the assertions that describe the agreed change.
- **Red before green.** Write or extend one test, run it, and see it fail for the reason you expect. Then write only enough code to pass it.
- **A test must be able to fail.** For a test that passes at once (characterization, or coverage of existing behaviour), break the rule it guards in a copy of `firmware/`, never in the repo, and record that it fails.
- **One slice at a time.** One test, one minimal change, then run the suite again.
- Refactoring is not part of the loop. It belongs to review.
- If the list turns out wrong (a test cannot be written at its seam, or a criterion needs another layer), stop and report the change to the list before you go on.

Run the suites on `native_sim` where twister supports it, and on the DK on Windows (the `dk-bench` skill).
Report what ran where, and what did not run.

## What a good test is here

- It tests behaviour through the module's public header, not static functions or internal state.
- The seam is the module's public API. Other modules are replaced by fakes at the module boundary (`src/fakes.c` in a suite), and nothing inside the module under test is faked.
- Fakes are pure recorders: they count calls and return fixed values, and they hold no retry or skip logic.
- Expected values come from an independent source: a literal, a worked example, the datasheet or the spec. Never recompute the expected value the way the code does.
- Boundaries: exactly at a threshold, one below, one above, the unknown or error input, and the same input repeated (no chatter).
- The assert message says what was fed in and what was expected:
  `zassert_equal(err, -ENOMEM, "begin with no free channel returned %d, want -ENOMEM", err);`
- The test name states the behaviour: `test_drive_without_free_channel`, not `test_safety_3`.

## Anti-patterns

- **Implementation-coupled**: asserts on call order or counts of an internal collaborator, or reads state that the header does not expose. It breaks on a refactor that keeps the behaviour.
- **Tautological**: the expected value is computed the same way as the code, so the test can never disagree.
- **Horizontal slicing**: writing all tests first, then all code. Work in vertical slices instead.
- **A new suite where an existing one already builds the module.** Extend the existing suite.
