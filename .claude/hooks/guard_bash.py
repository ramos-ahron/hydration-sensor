import json
import os
import posixpath
import re
import sys

SEGMENT = r"[^\n;&|]*"
RULES = [
    (
        rf"\bgit\b{SEGMENT}\bpush\b{SEGMENT}(--force\b|--force-with-lease\b|\s-[a-zA-Z]*f[a-zA-Z]*\b|\s\+[\w/.-])",
        "A force push rewrites history that others may have pulled.",
    ),
    (
        rf"\bgit\b{SEGMENT}\breset\b{SEGMENT}--hard\b",
        "git reset --hard discards uncommitted work. Use git stash or a new branch.",
    ),
    (
        rf"\bgit\b{SEGMENT}\bclean\b{SEGMENT}\s-[a-zA-Z]*f",
        "git clean -f deletes untracked files, which may be someone's notes or scripts.",
    ),
    (
        rf"\bgit\b{SEGMENT}\bbranch\b{SEGMENT}\s-D\b",
        "git branch -D deletes a branch with unmerged work. Use git branch -d.",
    ),
    (
        rf"\bgit\b{SEGMENT}\b(checkout|restore)\b(\s+--)?\s+\.(\s|$)",
        "This discards every uncommitted change in the tree. Name the files instead.",
    ),
    (
        r"--no-verify\b",
        "--no-verify skips the hooks that keep the checks honest.",
    ),
]

BASELINE = re.compile(r"firmware/tools/comment_baseline\.json")
BASELINE_WHY = (
    "Only `python firmware/tools/comment_ratchet.py --update` writes the comment baseline,"
    " and it never raises it (.claude/rules/comments.md)."
)
TEAM_FILES = re.compile(
    r"(claude\.md|agents\.md|\.aider\.conf\.yml|\.gemini/.*|\.claude/settings\.json"
    r"|\.claude/(rules|skills|agents|commands|hooks)(/.*)?)"
)
TEAM_FILES_WHY = (
    "This changes AGENTS.md, CLAUDE.md, an agent settings file or a team file under .claude/,"
    " which needs the user's approval (AGENTS.md, Change-safety rules)."
)

HEREDOC = re.compile(r"<<-?\s*(['\"]?)(\w+)\1[^\n]*\n.*?^\s*\2\s*$", re.DOTALL | re.MULTILINE)
QUOTED = re.compile(r"\"(?:[^\"\\]|\\.)*\"|'[^']*'")
SEPARATOR = re.compile(r"\n|;|&&|\|\||(?<![>|])\|(?!\|)|&")
REDIRECT = re.compile(r"\d*>>?\|?\s*(\S+)")
FD_DUP = re.compile(r"\d*>&\d+")
WRAPPERS = {"sudo", "command", "env", "&", "nohup", "time", "uv", "run", "uvx", "python", "-m"}
CHANGERS = {"cd", "pushd", "chdir", "set-location", "sl", "push-location"}
ABSOLUTE = re.compile(r"([a-z]:)?/|~", re.IGNORECASE)
COPIERS = {"cp", "copy", "copy-item", "cpi", "install", "ln", "rsync"}
MOVERS = {"mv", "move", "move-item", "mi", "ren", "rename", "rename-item", "rni"}
WRITERS = {
    "rm",
    "del",
    "erase",
    "remove-item",
    "ri",
    "rd",
    "rmdir",
    "touch",
    "mkdir",
    "md",
    "ni",
    "new-item",
    "set-content",
    "sc",
    "add-content",
    "ac",
    "out-file",
    "clear-content",
    "clc",
    "tee",
    "tee-object",
    "truncate",
}


def mask_quotes(command: str) -> tuple[str, list[str]]:
    quoted: list[str] = []

    def keep(found: re.Match[str]) -> str:
        quoted.append(found.group(0)[1:-1])
        return f"\x00{len(quoted) - 1}\x00"

    return QUOTED.sub(keep, command), quoted


def unmask(token: str, quoted: list[str]) -> str:
    return re.sub(r"\x00(\d+)\x00", lambda found: quoted[int(found.group(1))], token)


def plain_args(args: list[str]) -> list[str]:
    return [arg for arg in args if not arg.startswith("-")]


def written_by(name: str, args: list[str]) -> list[str]:
    paths = plain_args(args)
    flags = [arg.lower() for arg in args if arg.startswith("-")]
    if name in WRITERS or name in MOVERS:
        return paths
    if name in COPIERS:
        return paths[-1:]
    if name == "sed" and any(re.fullmatch(r"-[a-z]*i\S*|--in-place\S*", f) for f in flags):
        return paths
    if name == "perl" and any(re.fullmatch(r"-[a-z]*i\S*", f) for f in flags):
        return paths
    if name == "dd":
        return [arg[3:] for arg in args if arg.startswith("of=")]
    if name == "ruff":
        fixes = "format" in paths and "--check" not in flags and "--diff" not in flags
        if fixes or ("check" in paths and "--fix" in flags):
            return paths
    if name == "git":
        rest = args[2:] if args[:1] == ["-C"] else args
        sub = plain_args(rest)[:1]
        if sub == ["restore"] and "--staged" in flags and "--worktree" not in flags:
            return []
        if sub == ["rm"] and "--cached" in flags:
            return []
        if sub in (["checkout"], ["restore"], ["rm"], ["mv"]):
            return plain_args(rest)[1:]
    return []


def resolve(path: str, cwd: str) -> str:
    path = path.replace("\\", "/")
    if not ABSOLUTE.match(path):
        path = posixpath.join(cwd, path)
    return posixpath.normpath(path)


def write_targets(command: str, cwd: str) -> list[str]:
    masked, quoted = mask_quotes(HEREDOC.sub("", command))
    cwd = cwd.replace("\\", "/")
    targets: list[str] = []
    for segment in SEPARATOR.split(FD_DUP.sub(" ", masked)):
        written = [unmask(t, quoted) for t in REDIRECT.findall(segment)]
        tokens = [unmask(t, quoted) for t in REDIRECT.sub(" ", segment).split()]
        while tokens and (tokens[0].lower() in WRAPPERS or re.fullmatch(r"\w+=\S*", tokens[0])):
            tokens = tokens[1:]
        if tokens:
            name = re.sub(r"\.exe$", "", tokens[0].replace("\\", "/").rsplit("/", 1)[-1].lower())
            places = plain_args(tokens[1:])
            if name in CHANGERS and places:
                cwd = resolve(places[0], cwd)
                continue
            written += written_by(name, tokens[1:])
        targets += [resolve(target, cwd) for target in written]
    return targets


def repo_relative(path: str, project_dir: str) -> str | None:
    path = path.replace("\\", "/").lower()
    if re.match(r"([a-z]:)?/", path):
        root = project_dir.replace("\\", "/").lower().rstrip("/")
        roots = {root, re.sub(r"^([a-z]):", lambda d: "/" + d.group(1), root)}
        for prefix in roots:
            if path.startswith(prefix + "/"):
                return path[len(prefix) + 1 :]
        return None
    return re.sub(r"^(\./)+", "", path)


def touched(command: str, pattern: re.Pattern[str], project_dir: str, cwd: str) -> bool:
    for target in write_targets(command, cwd or project_dir):
        relative = repo_relative(target, project_dir)
        if relative is not None and pattern.fullmatch(relative):
            return True
    return False


def project() -> str:
    return os.environ.get("CLAUDE_PROJECT_DIR") or os.getcwd()


def reason(command: str, project_dir: str = "", cwd: str = "") -> str | None:
    for pattern, why in RULES:
        if re.search(pattern, command):
            return why
    if touched(command, BASELINE, project_dir or project(), cwd):
        return BASELINE_WHY
    return None


def ask_reason(command: str, project_dir: str = "", cwd: str = "") -> str | None:
    if touched(command, TEAM_FILES, project_dir or project(), cwd):
        return TEAM_FILES_WHY
    return None


def deny(why):
    return {
        "hookSpecificOutput": {
            "hookEventName": "PreToolUse",
            "permissionDecision": "deny",
            "permissionDecisionReason": f"Blocked by .claude/hooks/guard_bash.py: {why}"
            " Ask the user to run it if it is really needed.",
        }
    }


def ask(why):
    return {
        "hookSpecificOutput": {
            "hookEventName": "PreToolUse",
            "permissionDecision": "ask",
            "permissionDecisionReason": f".claude/hooks/guard_bash.py: {why}",
        }
    }


def selftest():
    blocked = [
        "git push --force origin main",
        "git push -f",
        "git push origin +main",
        "git push --force-with-lease",
        "cd x && git push origin main -fu",
        "git reset --hard HEAD~1",
        "git -C repo reset --hard",
        "git clean -fd",
        "git clean -xdf",
        "git branch -D old",
        "git checkout .",
        "git checkout -- .",
        "git restore .",
        "git commit --no-verify -m x",
        "echo {} > firmware/tools/comment_baseline.json",
        "Set-Content firmware/tools/comment_baseline.json '{}'",
        "cp /tmp/b.json firmware/tools/comment_baseline.json",
        "cd firmware/tools && echo {} > comment_baseline.json",
        "echo {} > firmware/../firmware/tools/comment_baseline.json",
        "pushd firmware && cp x tools/comment_baseline.json",
    ]
    allowed = [
        "git push origin features/agentic",
        "git status",
        "git reset HEAD file.c",
        "git reset --soft HEAD~1",
        "git clean -n",
        "git branch -d merged",
        "git checkout main",
        "git checkout -- firmware/src/main.c",
        "git restore firmware/src/main.c",
        "git log --format=%H -f",
        "python firmware/tools/comment_ratchet.py --update",
        "cat firmware/tools/comment_baseline.json",
        "git diff firmware/tools/comment_baseline.json",
        "git push origin main && echo -f done",
    ]
    asked = [
        "echo x > CLAUDE.md",
        "echo x > AGENTS.md",
        "sed -i 's/a/b/' AGENTS.md",
        "echo x > .gemini/settings.json",
        "echo x > .aider.conf.yml",
        "echo x >> .claude/rules/testing.md",
        "sed -i 's/a/b/' .claude/skills/ponytail/SKILL.md",
        "tee .claude/settings.json < new.json",
        "cp /tmp/x.md .claude/agents/firmware-reviewer.md",
        "mv a.py .claude/hooks/guard_bash.py",
        "rm -r .claude/commands",
        "git checkout -- CLAUDE.md",
        "git restore .claude/skills/hs-sdlc/SKILL.md",
        "Set-Content .claude\\rules\\comments.md 'x'",
        "Remove-Item .claude\\skills\\dk-bench -Recurse",
        "New-Item -ItemType Directory .claude/skills/new",
        "set-content CLAUDE.md x",
        "Set-Content -Path CLAUDE.md -Value x",
        "del .claude\\rules\\x.md",
        "copy x.md .claude\\rules\\x.md",
        "ren CLAUDE.md OLD.md",
        "Clear-Content CLAUDE.md",
        "rmdir /s .claude\\skills\\x",
        "echo x > claude.md",
        "echo x > .Claude\\Skills\\a.md",
        "sed -Ei 's/a/b/' CLAUDE.md",
        "sed --in-place 's/a/b/' CLAUDE.md",
        "perl -pi -e 's/a/b/' CLAUDE.md",
        "uv run ruff format .claude/hooks",
        "uv run ruff check --fix .claude/hooks/guard_bash.py",
        "echo x >| CLAUDE.md",
        'echo x > "CLAUDE.md"',
        "dd if=x of=.claude/settings.json",
        "echo x > ./CLAUDE.md",
        "echo x > C:\\repo\\CLAUDE.md",
        "echo x > /c/repo/.claude/rules/a.md",
        "ls; echo x > CLAUDE.md",
        "cd .claude && echo x > settings.json",
        "echo x > firmware/../AGENTS.md",
        "cd firmware; cd ..; echo x > CLAUDE.md",
    ]
    not_asked = [
        "cat CLAUDE.md",
        "cat AGENTS.md",
        "cd .. && echo x > CLAUDE.md",
        "cd firmware && echo x > CLAUDE.md",
        "cat .gemini/settings.json",
        "git diff CLAUDE.md .claude/skills",
        "git log -S x -- .claude/rules/testing.md",
        "grep -n rule .claude/rules/*.md > /tmp/out.txt",
        "echo x > CLAUDE.local.md",
        "echo x > .claude/settings.local.json",
        "cp firmware/a.c firmware/b.c",
        "python .claude/hooks/guard_bash.py --selftest",
        "git checkout main",
        "grep -n '->' CLAUDE.md",
        "rg '=>' .claude/skills",
        "grep -rn 'rm -rf' .claude/hooks",
        "git log --grep=restore -- CLAUDE.md",
        "git log --format='%h -> %s' -- .claude/rules",
        "git diff > /tmp/d.patch -- CLAUDE.md",
        "cp CLAUDE.md /tmp/CLAUDE.md.bak",
        "cp -r .claude/skills ~/scratch/",
        "Copy-Item .claude\\skills\\x C:\\tmp\\x -Recurse",
        "cp x ~/.claude/skills/foo/SKILL.md",
        "echo x > ~/.claude/CLAUDE.md",
        "echo x > C:\\Users\\me\\.claude\\settings.json",
        "git commit -m 'Ask before cp to CLAUDE.md'",
        "git commit -F - <<'EOF'\nSubject\n\necho x > CLAUDE.md\nEOF",
        'echo \'{"command": "echo x > CLAUDE.md"}\' | python .claude/hooks/guard_bash.py',
        "git restore --staged CLAUDE.md",
        "git rm --cached .claude/skills/x/SKILL.md",
        "echo x > .claude/rules-draft.md",
        "echo x > .claude/settings.json.bak",
        "echo x > .claude/worktrees/w/firmware/a.c",
        "uv run ruff format --check .claude/hooks",
        "make 2>&1 | tee build.log",
    ]
    for command in blocked:
        assert reason(command, "C:\\repo"), f"not blocked: {command}"
    assert reason("echo {} > comment_baseline.json", "C:\\repo", "C:\\repo\\firmware\\tools")
    assert ask_reason("echo x > settings.json", "C:\\repo", "/c/repo/.claude")
    assert ask_reason("echo x > ../AGENTS.md", "C:\\repo", "C:\\repo\\firmware")
    assert ask_reason("echo x > CLAUDE.md", "C:\\repo", "C:\\other") is None
    for command in allowed:
        assert reason(command, "C:\\repo") is None, f"blocked: {command}"
    for command in asked:
        assert ask_reason(command, "C:\\repo"), f"not asked: {command}"
    for command in not_asked:
        assert ask_reason(command, "C:\\repo") is None, f"asked: {command}"
    print("selftest ok")
    return 0


def main(argv):
    if argv[:1] == ["--selftest"]:
        return selftest()
    event = json.load(sys.stdin)
    command = event.get("tool_input", {}).get("command", "")
    cwd = event.get("cwd", "")
    why = reason(command, cwd=cwd)
    if why:
        print(json.dumps(deny(why)))
        return 0
    why = ask_reason(command, cwd=cwd)
    if why:
        print(json.dumps(ask(why)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
