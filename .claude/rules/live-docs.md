# Live documentation

Training data is older than the tools this repo uses, and it mixes SDK versions.
Look up any API, Kconfig symbol, devicetree binding, west or twister option, or library call before you use or explain it.

## Where to look, in this order

1. The pinned source tree is the truth for this build: nRF Connect SDK v3.2.4, which ships Zephyr 4.2.99 (`zephyr/VERSION`).
   Read headers, Kconfig files and bindings in the local SDK checkout (see `CLAUDE.local.md` for its path) or in the build output (`build/zephyr/.config`, `build/zephyr/zephyr.dts`).
2. `nordic` MCP server: Nordic's official search over nRF Connect SDK docs, DevAcademy and DevZone.
   Name the version (v3.2.4) in the query.
3. `zephyr-docs` MCP server: the Zephyr project's search over its docs, source, API reference, issues and pull requests.
   It indexes `main`, which is newer than 4.2.99: check an answer against the local tree before you use it.
4. `context7` MCP server: current docs for the Python libraries (bleak, pytest, mypy, ruff, uv) and other public libraries.
   Check the version against `uv.lock` before you use an answer.

## Rules

- MUST: when a docs answer and the pinned source tree disagree, the source tree wins. Say that they disagree.
- MUST: cite where a fact came from (file path, or the doc page the server returned) when it decides a design or review choice.
- SHOULD: if no source confirms a fact, say it is unverified instead of answering from memory.
- The servers are in `.mcp.json`. `nordic` needs a myNordic sign-in and `zephyr-docs` a Kapa sign-in: each person runs `/mcp` once to sign in. `context7` needs no sign-in.
