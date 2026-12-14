import ast
import io
import json
import re
import subprocess
import sys
import tokenize
from collections import Counter
from pathlib import Path

BASELINE = Path(__file__).with_name("comment_baseline.json")
C_SUFFIXES = {".c", ".h", ".cpp", ".hpp", ".cc", ".overlay", ".dts", ".dtsi"}
HASH_SUFFIXES = {".cmake", ".conf", ".yaml", ".yml", ".toml", ".faults"}
HASH_NAMES = {
    ".gitignore",
    ".gitattributes",
    ".clang-format",
    ".clang-tidy",
    ".shellcheckrc",
    "CMakeLists.txt",
    "Dockerfile",
}
FORBIDDEN_SUFFIXES = {".ps1"}
FORBIDDEN_REASON = "PowerShell scripts are not allowed. Write a bash .sh script (AGENTS.md)."
MARK = "\0"

Span = tuple[int, int] | tuple[int, int, str]


def language(path):
    p = Path(path)
    if p.suffix in C_SUFFIXES:
        return "c"
    if p.suffix == ".py":
        return "py"
    if p.suffix == ".puml":
        return "puml"
    if p.name.startswith("Kconfig"):
        return "kconfig"
    if p.suffix == ".sh" or p.parent.name == ".githooks":
        return "sh"
    if p.suffix in HASH_SUFFIXES or p.name in HASH_NAMES:
        return "hash"
    return None


def line_end(src, i):
    end = src.find("\n", i)
    return len(src) if end < 0 else end


def c_spans(src):
    spans, i, n = [], 0, len(src)
    while i < n:
        if src[i] in "\"'":
            word = re.findall(r"[\w']*$", src[:i])[0]
            if src[i] == "'" and word[:1].isdigit():
                i += 1
                continue
            quote, i = src[i], i + 1
            while i < n and src[i] not in (quote, "\n"):
                i += 2 if src[i] == "\\" else 1
            i += 1
        elif src[i] == "<" and re.search(r"^[ \t]*#[ \t]*include[ \t]*$", src[:i], re.M):
            close = src.find(">", i)
            i = line_end(src, i) if close < 0 else close + 1
        elif src.startswith("//", i):
            end = line_end(src, i)
            while end < n and src[end - 1] == "\\":
                end = line_end(src, end + 1)
            spans.append((i, end))
            i = end
        elif src.startswith("/*", i):
            end = src.find("*/", i + 2)
            end = n if end < 0 else end + 2
            spans.append((i, end))
            i = end
        else:
            i += 1
    return spans


def hash_spans(src, kconfig=False, shebang=False):
    spans, offset, help_indent, skip_to = [], 0, None, 0
    for line in src.split("\n"):
        start, offset = offset, offset + len(line) + 1
        if start < skip_to or (shebang and start == 0 and line.startswith("#!")):
            continue
        indent = len(line.expandtabs()) - len(line.expandtabs().lstrip())
        if help_indent is not None and (not line.strip() or indent > help_indent):
            continue
        help_indent = indent if kconfig and line.strip() in ("help", "---help---") else None
        quote = None
        for k, ch in enumerate(line):
            if quote:
                quote = None if ch == quote else quote
            elif ch in "\"'" and not (k and line[k - 1].isalnum()):
                quote = ch
            elif ch == "#" and (k == 0 or line[k - 1] in " \t"):
                bracket = re.match(r"#\[(=*)\[", line[k:])
                end = start + len(line)
                if bracket:
                    close = src.find("]" + bracket.group(1) + "]", start + k)
                    end = len(src) if close < 0 else close + len(bracket.group(1)) + 2
                    skip_to = end
                spans.append((start + k, end))
                break
    return spans


def puml_spans(src):
    spans = [m.span() for m in re.finditer(r"/'.*?'/", src, re.S)]
    for m in re.finditer(r"^[ \t]*('.*)$", src, re.M):
        if not any(a <= m.start(1) < b for a, b in spans):
            spans.append(m.span(1))
    return sorted(spans)


def py_spans(src):
    lines = src.split("\n")
    starts = [0]
    for line in lines:
        starts.append(starts[-1] + len(line) + 1)

    def at(row, col):
        return starts[row - 1] + col

    def at_byte(row, col):
        return at(row, len(lines[row - 1].encode()[:col].decode()))

    spans: list[Span] = []
    for tok in tokenize.generate_tokens(io.StringIO(src).readline):
        shebang = tok.start[0] == 1 and tok.string.startswith("#!")
        if tok.type == tokenize.COMMENT and not shebang:
            spans.append((at(*tok.start), at(*tok.end)))
    for node in ast.walk(ast.parse(src)):
        body = getattr(node, "body", None)
        if not (isinstance(body, list) and body and isinstance(body[0], ast.Expr)):
            continue
        doc = body[0]
        if not (isinstance(doc.value, ast.Constant) and isinstance(doc.value.value, str)):
            continue
        start = at_byte(doc.lineno, doc.col_offset)
        end = at_byte(doc.end_lineno, doc.end_col_offset)
        end += len(re.findall(r"^[ \t]*(?:;[ \t]*)?", src[end:])[0])
        if len(body) == 1 and not isinstance(node, ast.Module):
            spans.append((start, end, "pass"))
        else:
            spans.append((start, end))
    return sorted(spans)


def spans(path, src):
    lang = language(path)
    if lang == "c":
        return c_spans(src)
    if lang == "py":
        return py_spans(src)
    if lang == "puml":
        return puml_spans(src)
    if lang in ("hash", "kconfig", "sh"):
        return hash_spans(src, kconfig=lang == "kconfig", shebang=lang == "sh")
    return []


def strip(src, found):
    for start, end, *text in sorted(found, reverse=True):
        src = src[:start] + (text[0] if text else MARK) + src[end:]
    out: list[str] = []
    dropped = False
    for line in src.split("\n"):
        if MARK in line and not line.replace(MARK, "").strip():
            dropped = True
            continue
        if dropped and not line.strip() and (not out or not out[-1].strip()):
            dropped = False
            continue
        dropped = False
        if MARK in line:
            line = re.sub(rf"(?<=\S){MARK}+(?=\S)", " ", line).replace(MARK, "").rstrip()
        out.append(line)
    return "\n".join(out)


def root():
    top = ["git", "rev-parse", "--show-toplevel"]
    return Path(subprocess.run(top, capture_output=True, text=True, check=True).stdout.strip())


def ls_files():
    names = subprocess.run(
        ["git", "ls-files", "-z"], cwd=root(), capture_output=True, text=True, check=True
    ).stdout
    return [name for name in names.split("\0") if name]


def forbidden(names):
    return sorted(name for name in names if Path(name).suffix in FORBIDDEN_SUFFIXES)


def tracked():
    top = root()
    return [(name, top / name) for name in ls_files() if language(name)]


def counts():
    result = {}
    for name, path in tracked():
        n = len(spans(name, path.read_text(encoding="utf-8")))
        if n:
            result[name] = n
    return result


def check():
    base = json.loads(BASELINE.read_text())
    now = counts()
    up = {p: (base.get(p, 0), n) for p, n in now.items() if n > base.get(p, 0)}
    down = {p: (n, now.get(p, 0)) for p, n in base.items() if now.get(p, 0) < n}
    for path, (old, new) in sorted(up.items()):
        print(
            f"::error file={path}::{new} comments, the baseline allows {old}."
            " Delete it: a reason goes in the commit message, a fact in a name or a test."
        )
    for path, (old, new) in sorted(down.items()):
        print(
            f"::error file={path}::{new} comments, below the baseline of {old}."
            " Run comment_ratchet.py --update."
        )
    bad = forbidden(ls_files())
    for path in bad:
        print(f"::error file={path}::{FORBIDDEN_REASON}")
    print(f"comments: {sum(now.values())}, baseline: {sum(base.values())}")
    return 1 if up or down or bad else 0


def update():
    base = json.loads(BASELINE.read_text()) if BASELINE.exists() else None
    now = counts()
    if base is not None:
        up = [p for p, n in now.items() if n > base.get(p, 0)]
        if up:
            print("The baseline cannot go up: " + ", ".join(sorted(up)))
            return 1
    text = json.dumps(dict(sorted(now.items())), indent=2) + "\n"
    BASELINE.write_text(text, encoding="utf-8", newline="\n")
    print(f"baseline: {sum(now.values())} comments in {len(now)} files")
    return 0


def report():
    groups: tuple[Counter[str], Counter[str]] = Counter(), Counter()
    for name, path in tracked():
        src = path.read_text(encoding="utf-8")
        found = spans(name, src)
        kind = path.suffix or path.name
        groups[0][kind] += len(found)
        groups[1][kind] += src.count("\n") - strip(src, found).count("\n")
    print(f"{'type':<16}{'comments':>10}{'lines':>8}")
    for kind in sorted(groups[0], key=lambda k: -groups[1][k]):
        print(f"{kind:<16}{groups[0][kind]:>10}{groups[1][kind]:>8}")
    print(f"{'total':<16}{sum(groups[0].values()):>10}{sum(groups[1].values()):>8}")
    return 0


def strip_files(paths):
    for path in paths:
        src = Path(path).read_text(encoding="utf-8")
        Path(path).write_text(strip(src, spans(path, src)), encoding="utf-8", newline="\n")
    return 0


def expect(found, src, count, result):
    assert len(found) == count, (src, found)
    assert strip(src, found) == result, (src, strip(src, found))


def selftest():
    c = "int a = 1; // one\n/* two\n   lines */\n"
    c += 'char *s = "// no", t = \'"\';\n\nx(); /* 3 */ y();\n'
    expect(c_spans(c), c, 3, 'int a = 1;\nchar *s = "// no", t = \'"\';\n\nx();  y();\n')
    c = "a;\n\n// gone\n\nb;\n"
    expect(c_spans(c), c, 1, "a;\n\nb;\n")
    c = "#error don't\nint x; // one\n#if 0\nit's\n#endif\nint n = 1'000; // two\n"
    expect(c_spans(c), c, 2, "#error don't\nint x;\n#if 0\nit's\n#endif\nint n = 1'000;\n")
    c = "#include <a//b.h>\nchar c = u8'a'; // one\nint/**/x;\n// two \\\nthree\ny;\n"
    expect(c_spans(c), c, 3, "#include <a//b.h>\nchar c = u8'a';\nint x;\ny;\n")
    conf = '# head\nA=1  # tail\nB="x # y"\nC=it\'s # z\n'
    expect(hash_spans(conf), conf, 3, 'A=1\nB="x # y"\nC=it\'s\n')
    sh = "#!/bin/sh\n# gone\nexec bash x.sh\n"
    expect(spans("ci/x.sh", sh), sh, 1, "#!/bin/sh\nexec bash x.sh\n")
    expect(spans(".githooks/pre-commit", sh), sh, 1, "#!/bin/sh\nexec bash x.sh\n")
    expect(spans("a.conf", sh), sh, 2, "exec bash x.sh\n")
    sh = "a=1\n#!/bin/sh\n"
    expect(spans("ci/x.sh", sh), sh, 1, "a=1\n")
    cmake = "a()\n#[==[ one\ntwo ]==] b()\nc() # three\n"
    expect(hash_spans(cmake), cmake, 2, "a()\n b()\nc()\n")
    kconfig = 'config A\n\tbool "a"\n\thelp\n\t  Text # kept.\n\n# gone\nconfig B\n'
    expect(
        hash_spans(kconfig, True),
        kconfig,
        1,
        'config A\n\tbool "a"\n\thelp\n\t  Text # kept.\n\nconfig B\n',
    )
    puml = "@startuml\n' one\nA -> B : it's\n/' two\n'/\n@enduml\n"
    expect(puml_spans(puml), puml, 2, "@startuml\nA -> B : it's\n@enduml\n")
    py = '#!/usr/bin/env python\n"""Doc."""\nx = "#"  # c\n\n\n'
    py += 'def f():\n    """Doc."""\n    return x\n'
    expect(py_spans(py), py, 3, '#!/usr/bin/env python\nx = "#"\n\n\ndef f():\n    return x\n')
    py = 'class A:\n    """Doc."""\n\n\ndef f(): """d"""; return 1\n'
    expect(py_spans(py), py, 2, "class A:\n    pass\n\n\ndef f(): return 1\n")
    ast.parse(strip(py, py_spans(py)))
    assert language("firmware/tests/led/CMakeLists.txt") == "hash"
    assert language("ci/Dockerfile") == "hash"
    assert language(".clang-tidy") == "hash"
    assert language(".shellcheckrc") == "hash"
    assert language("ci/flash.ps1") is None
    assert forbidden(["ci/flash.sh", "ci/flash.ps1", "a/B.ps1", "notes.ps1.md"]) == [
        "a/B.ps1",
        "ci/flash.ps1",
    ]
    assert language("docs/assets/operations/data/o4/head_drain.decoder.txt") is None
    print("selftest ok")
    return 0


def main(argv):
    if argv[:1] == ["--update"]:
        return update()
    if argv[:1] == ["--report"]:
        return report()
    if argv[:1] == ["--strip"]:
        return strip_files(argv[1:])
    if argv[:1] == ["--selftest"]:
        return selftest()
    return check()


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
