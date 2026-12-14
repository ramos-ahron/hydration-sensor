---
name: hs-spec
description: Use when an agreed plan for a Hard or Critical task needs a spec, or the user asks to write a spec, file an issue for this work, or put it in GitHub and Jira. Writes the spec as a GitHub issue and makes sure a Jira KAN issue covers it, in plain words for non-technical readers, linked both ways.
---

# Write the spec

The spec is a GitHub issue for the people who build the change.
Every spec also has a Jira issue in project `KAN` on `hydrosense-uofc.atlassian.net`, for the people who follow the project without reading code.
The two link to each other.

Write from what the conversation already settled.
Do not interview the user again; if a decision is missing, go back to `hs-grill` for it.

## Steps

1. Read `GLOSSARY.md` and the code the change touches.
2. Propose the test seams: the public headers of the modules the change touches, as high as possible and as few as possible.
   Confirm them with the user.
3. Draft the GitHub issue with the template below.
4. Find the Jira issue, through the Atlassian MCP server in `.mcp.json`:
   - Search `KAN` with JQL for the feature, the module and the glossary terms (`project = KAN AND text ~ "<words>"`).
   - If an issue covers this work, or is the epic or story it belongs to, use it.
   - If an issue is only related, ask the user whether to use it or to create a new one linked to it.
   - If none exists, draft a new one.
5. Draft the Jira text, or the addition to an existing issue, for a non-technical reader:
   - what changes for the person who wears the device, or for the team
   - why it matters
   - how we will know it works
   - no file paths, function names or acronyms; explain a glossary term the first time it appears
   - the link to the GitHub issue
6. Show both drafts to the user and ask before you create or edit either one.
7. After the user agrees:
   - Create the GitHub issue as `github-issues` says, with the label `ready-for-agent` or `ready-for-human`.
   - Create or edit the Jira issue.
   - Link them both ways: the first line of the GitHub issue body is `Jira: [KAN-<n>](<url>)`, and the Jira issue gets a web link to the GitHub issue.
     If the Atlassian server offers no operation for a web link (search with its `discover` tool), put the GitHub URL in the Jira description.
8. Report both links.

## GitHub issue template

```markdown
Jira: [KAN-<n>](<url>)

## Problem
What is wrong or missing, from the point of view of the wearer, the laptop or the team.

## Solution
What changes, from the same point of view.

## Acceptance criteria
1. A numbered, testable behaviour, in glossary terms.

## Decisions
- The modules that change, and how their public headers change.
- Thread, ISR and flash rules the change must keep.
- Who can observe the change outside its module (packet, Log layout, reports, CI).

## Tests
- The seam and the layer for each criterion: ztest on `native_sim`, the DK, `--selftest`, fuzz.
- The existing suite to extend.

## Not in scope
- What this issue does not do.
```

Leave file paths and code out of the spec; they go stale.
A snippet from a prototype that settles a decision (a state table, a packet layout) may stay, marked as from the prototype.
