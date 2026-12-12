import argparse
import io
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import time
from collections.abc import Iterator, Sequence
from contextlib import contextmanager
from dataclasses import dataclass, field
from pathlib import Path
from typing import IO

from ci.tools import dk

BOARD = "nrf52840dk/nrf52840"
REPO_OF_SCRIPT = Path(__file__).resolve().parents[2]
POLL_SECONDS = 15
WINDOWS_MAX_WORK_PATH_CHARS = 16
COPY_EXCLUDED_DIRS = ("build", "twister-out", ".venv", "__pycache__")
FAILING_STATUSES = ("FAIL", "HUNG")


class VerifyError(Exception):
    pass


@dataclass(frozen=True)
class Result:
    step: str
    status: str
    detail: str
    seconds: float


@dataclass(frozen=True)
class Suite:
    name: str
    status: str
    reason: str
    passed: int
    total: int


@dataclass(frozen=True)
class Options:
    source: Path | None
    work: Path | None
    scenarios: list[str]
    app_args: list[str]
    no_app: bool
    pre_build: bool
    build_only: bool
    no_tests: bool
    no_format: bool
    flash_app: bool
    retry_flash_timeout: bool
    silence_minutes: float
    dk_serial: str | None
    dk_port: str | None
    ncs_root: Path
    ncs: Path | None
    toolchain: Path | None
    clang_format: str | None


@dataclass
class Run:
    results: list[Result] = field(default_factory=list)

    @property
    def failed(self) -> bool:
        return any(r.status in FAILING_STATUSES for r in self.results)

    def add(self, step: str, status: str, detail: str, seconds: float) -> None:
        self.results.append(Result(step, status, detail, seconds))
        print(f"[{status}] {step}: {detail}", flush=True)

    def passed(self, step: str) -> bool:
        return any(r.step == step and r.status == "PASS" for r in self.results)


def pinned_value(file: Path, pattern: str) -> str | None:
    if not file.is_file():
        return None
    m = re.search(pattern, file.read_text())
    return m.group(1) if m else None


def find_toolchain(root: Path, version: str | None) -> Path | None:
    index = root / "toolchains" / "toolchains.json"
    if not version or not index.is_file():
        return None
    for entry in json.loads(index.read_text()):
        for toolchain in entry.get("toolchains", []):
            if version in toolchain.get("ncs_versions", []):
                return root / "toolchains" / str(toolchain["identifier"]["bundle_id"])
    return None


def toolchain_env(toolchain: Path, base: dict[str, str]) -> dict[str, str]:
    env = dict(base)
    doc = json.loads((toolchain / "environment.json").read_text())
    for var in doc["env_vars"]:
        if var["type"] == "string":
            value = var["value"]
        else:
            value = os.pathsep.join(str(toolchain / v) for v in var["values"])
        old = env.get(var["key"])
        if var.get("existing_value_treatment") == "prepend_to" and old:
            value = value + os.pathsep + old
        env[var["key"]] = value
    if dk.on_windows():
        env["PYTHONHOME"] = str(toolchain / "opt" / "bin")
    return env


def read_twister(out: Path) -> list[Suite] | None:
    file = out / "twister.json"
    if not file.is_file():
        return None
    suites = []
    for s in json.loads(file.read_text()).get("testsuites", []):
        cases = s.get("testcases", [])
        suites.append(
            Suite(
                name=s["name"].split("/")[-1],
                status=s.get("status", ""),
                reason=s.get("reason", "") or "",
                passed=sum(1 for c in cases if c.get("status") == "passed"),
                total=len(cases),
            )
        )
    return suites


def bad_suites(suites: Sequence[Suite], only_build: bool) -> list[Suite]:
    ok = ("passed", "built", "not run") if only_build else ("passed",)
    return [s for s in suites if s.status not in ok and s.status not in ("filtered", "skipped")]


def flash_failure(out: list[str], code: int) -> str:
    errors = [line.removeprefix("error: ") for line in out if line.startswith("error: ")]
    return f"ci/flash.sh: {errors[-1] if errors else f'exit {code}'}"


def flash_timeouts_only(bad: Sequence[Suite]) -> bool:
    return bool(bad) and all("flash" in s.reason.lower() for s in bad)


def split_scenarios(values: Sequence[str]) -> list[str]:
    return [s for v in values for s in v.split(",") if s]


def tail(log: Path, lines: int) -> str:
    text: list[str] = []
    for f in (log, Path(f"{log}.err")):
        if f.is_file() and f.stat().st_size > 0:
            text += f.read_text(encoding="utf-8", errors="replace").splitlines()[-lines:]
    return "\n".join(text)


def summary_markdown(results: Sequence[Result], source_line: str) -> str:
    verdict = "FAIL" if any(r.status in FAILING_STATUSES for r in results) else "PASS"
    md = [
        f"# verify.sh: {verdict}",
        "",
        f"Source: {source_line}",
        "",
        "| Step | Status | Seconds | Detail |",
        "|---|---|---|---|",
    ]
    for r in results:
        detail = re.sub(r"\r?\n", "<br>", r.detail).replace("|", "\\|")
        md.append(f"| {r.step} | {r.status} | {round(r.seconds)} | {detail} |")
    return "\n".join(md) + "\n"


def kill_tree(p: "subprocess.Popen[bytes]") -> None:
    if sys.platform == "win32":
        subprocess.run(["taskkill", "/T", "/F", "/PID", str(p.pid)], capture_output=True)
    else:
        os.killpg(p.pid, signal.SIGKILL)
    p.wait()


def run_watched(
    cmd: Sequence[str],
    log: Path,
    cwd: Path,
    env: dict[str, str],
    silence_minutes: float,
    poll_seconds: float = POLL_SECONDS,
) -> int | None:
    err = Path(f"{log}.err")
    log.unlink(missing_ok=True)
    err.unlink(missing_ok=True)
    with log.open("wb") as out, err.open("wb") as errf:
        p = subprocess.Popen(
            list(cmd), cwd=cwd, env=env, stdout=out, stderr=errf, start_new_session=True
        )
        last_size = -1
        last_change = time.monotonic()
        while True:
            try:
                return p.wait(timeout=poll_seconds)
            except subprocess.TimeoutExpired:
                pass
            size = sum(f.stat().st_size for f in (log, err) if f.is_file())
            if size != last_size:
                last_size = size
                last_change = time.monotonic()
            elif time.monotonic() - last_change >= silence_minutes * 60:
                kill_tree(p)
                return None


@contextmanager
def work_lock(work: Path) -> Iterator[None]:
    busy = f"Another verify.sh run is using {work}. Wait for it, or pass a different --work."
    try:
        f = (work / "verify.lock").open("a+b")
    except PermissionError as e:
        raise VerifyError(busy) from e
    with f:
        try:
            if sys.platform == "win32":
                import msvcrt

                msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl

                fcntl.flock(f.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as e:
            raise VerifyError(busy) from e
        yield


def mirror(source: Path, dest: Path) -> None:
    if dest.exists():
        shutil.rmtree(dest)
    shutil.copytree(source, dest, ignore=shutil.ignore_patterns(*COPY_EXCLUDED_DIRS))


def git(repo: Path, *args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(["git", "-C", str(repo), *args], capture_output=True, text=True)


def default_bash() -> str:
    found = os.environ.get("HS_BASH") or shutil.which("bash")
    if not found:
        raise VerifyError("bash is not on PATH; it runs ci/linux-docker.sh for the app build.")
    return found


class Verifier:
    def __init__(self, opts: Options) -> None:
        self.o = opts
        self.run = Run()
        self.ci_dir = REPO_OF_SCRIPT / "ci"
        self.app_export = dk.default_export() / "app"
        self.repo: Path | None = None
        self.work = Path()
        self.copy = Path()
        self.ncs = Path()
        self.toolchain = Path()
        self.west_env: dict[str, str] = {}
        self.dk_serial = opts.dk_serial
        self.dk_port = opts.dk_port

    @property
    def run_device(self) -> bool:
        return not self.o.no_tests and not self.o.build_only

    def resolve(self) -> tuple[Path, str, bool]:
        if self.o.source is not None:
            source = self.o.source.resolve()
        else:
            top = git(REPO_OF_SCRIPT, "rev-parse", "--show-toplevel")
            if top.returncode != 0:
                raise VerifyError(f"No --source, and {REPO_OF_SCRIPT} is not in a git checkout.")
            source = (Path(top.stdout.strip()) / "firmware").resolve()
        if not source.is_dir():
            raise VerifyError(f"No firmware folder at {source}.")

        top = git(source, "rev-parse", "--show-toplevel")
        ncs_version = None
        head, dirty = "(not a git checkout)", False
        if top.returncode == 0 and top.stdout.strip():
            self.repo = Path(top.stdout.strip())
            head = git(self.repo, "rev-parse", "--short", "HEAD").stdout.strip()
            status = git(
                self.repo, "status", "--porcelain", "--untracked-files=no", "--", str(source)
            )
            dirty = bool(status.stdout.strip())
            build_yml = self.repo / ".github" / "workflows" / "build.yml"
            ncs_version = pinned_value(build_yml, r"NCS_VERSION:\s*(\S+)")

        if not self.o.no_app:
            if shutil.which("docker") is None:
                raise VerifyError(
                    "The app build runs in Docker through ci/linux-docker.sh, and docker is not "
                    "on PATH. Start Docker Desktop, or pass --no-app."
                )
            if source != (REPO_OF_SCRIPT / "firmware").resolve():
                raise VerifyError(
                    f"ci/linux-docker.sh builds {REPO_OF_SCRIPT / 'firmware'}, not {source}. "
                    "Run the verify.sh of that checkout, or pass --no-app."
                )

        if self.o.ncs is not None:
            self.ncs = self.o.ncs
        elif ncs_version:
            self.ncs = self.o.ncs_root / ncs_version
        else:
            raise VerifyError(
                "Cannot read NCS_VERSION from .github/workflows/build.yml. "
                "Pass --ncs or set HS_NCS."
            )
        toolchain = self.o.toolchain or find_toolchain(self.o.ncs_root, ncs_version)
        if not (self.ncs / "zephyr").is_dir():
            raise VerifyError(
                f"No NCS workspace at {self.ncs}. Install NCS {ncs_version} under "
                f"{self.o.ncs_root}, or pass --ncs or set HS_NCS."
            )
        if toolchain is None or not (toolchain / "environment.json").is_file():
            raise VerifyError(
                f"No toolchain for NCS {ncs_version} in "
                f"{self.o.ncs_root / 'toolchains' / 'toolchains.json'}. "
                "Pass --toolchain or set HS_TOOLCHAIN."
            )
        self.toolchain = toolchain
        self.work = self.o.work or self.o.ncs_root / "tmp" / "v"
        if dk.on_windows() and len(str(self.work)) > WINDOWS_MAX_WORK_PATH_CHARS:
            print(
                f"warning: work folder '{self.work}' is long. "
                "Long paths break Zephyr builds on Windows (MAX_PATH)."
            )

        if self.run_device or self.o.flash_app:
            if not self.dk_serial:
                serials = dk.dk_serials(dk.find_nrfutil(self.toolchain, self.o.ncs_root))
                if len(serials) > 1:
                    raise VerifyError(
                        f"More than one DK is connected ({', '.join(serials)}). "
                        "Pass --dk-serial or set HS_DK_SERIAL."
                    )
                self.dk_serial = serials[0] if serials else None
            if not self.dk_serial:
                raise VerifyError(
                    "No nRF52840 DK found. Connect the DK, or pass --dk-serial or set HS_DK_SERIAL."
                )
            if not self.dk_port and self.run_device:
                self.dk_port = dk.find_dk_port(self.dk_serial)
                if not self.dk_port:
                    raise VerifyError(
                        f"No shell port found for DK {self.dk_serial}. "
                        "Pass --dk-port or set HS_DK_PORT."
                    )
        return source, head, dirty

    def twister(
        self, step: str, out: Path, scenarios: Sequence[str], only_build: bool
    ) -> list[Suite] | None:
        west = shutil.which("west", path=self.west_env.get("PATH"))
        if west is None:
            self.run.add(step, "FAIL", f"west not found in the toolchain {self.toolchain}", 0)
            return None
        cmd = [west, "twister", "-T", f"{self.copy}/tests", "-p", BOARD, "-O", str(out)]
        cmd.append("--inline-logs")
        for s in scenarios:
            cmd += ["-s", s]
        if only_build:
            cmd.append("--build-only")
        else:
            cmd += ["--device-testing", "--device-serial", str(self.dk_port)]
            cmd.append(f"--west-flash=--dev-id={self.dk_serial},--pinreset")
        shutil.rmtree(out, ignore_errors=True)
        log = Path(f"{out}.log")
        start = time.monotonic()
        code = run_watched(cmd, log, self.ncs, self.west_env, self.o.silence_minutes)
        secs = time.monotonic() - start
        if code is None:
            hung = f"no output for {self.o.silence_minutes:g} min, stopped. Log: {log}"
            self.run.add(step, "HUNG", hung, secs)
            return None
        suites = read_twister(out)
        if suites is None:
            detail = f"twister exit {code}, no twister.json. Log tail:\n{tail(log, 20)}"
            self.run.add(step, "FAIL", detail, secs)
            return None
        if not suites:
            detail = f"twister exit {code}, no suite matched. Log tail:\n{tail(log, 10)}"
            self.run.add(step, "FAIL", detail, secs)
            return None
        bad = bad_suites(suites, only_build)
        if only_build:
            built = "; ".join(f"{s.name} ({s.total} cases)" for s in suites)
            detail = f"{len(suites)} suites built. {built}"
        else:
            listed = "; ".join(f"{s.name} {s.passed}/{s.total} {s.status}" for s in suites)
            cases = sum(s.passed for s in suites)
            total = sum(s.total for s in suites)
            detail = f"{cases}/{total} cases in {len(suites)} suites. {listed}"
        if code != 0 or bad:
            reasons = "; ".join(f"{s.name}: {s.reason}" for s in bad)
            self.run.add(step, "FAIL", f"{detail}. Failed: {reasons}", secs)
        else:
            self.run.add(step, "PASS", detail, secs)
        return bad

    def repo_script(self, step: str, script: str, args: Sequence[str]) -> None:
        assert self.repo is not None
        start = time.monotonic()
        done = subprocess.run(
            [sys.executable, str(self.repo / script), *args],
            cwd=self.repo,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        secs = time.monotonic() - start
        lines = done.stdout.rstrip("\n").splitlines()
        if done.returncode != 0:
            self.run.add(step, "FAIL", f"exit {done.returncode}:\n{done.stdout.rstrip()}", secs)
        else:
            self.run.add(step, "PASS", lines[-1] if lines else "", secs)

    def copy_source(self, source: Path) -> None:
        start = time.monotonic()
        try:
            mirror(source, self.copy)
        except OSError as e:
            self.run.add("copy", "FAIL", str(e), time.monotonic() - start)
            return
        self.run.add("copy", "PASS", f"{source} -> {self.copy}", time.monotonic() - start)

    def app_build(self) -> None:
        cmd = [default_bash(), str(self.ci_dir / "linux-docker.sh"), "build", "-p", "always"]
        if self.o.app_args:
            cmd += ["--", *self.o.app_args]
        log = self.work / "app-build.log"
        start = time.monotonic()
        code = run_watched(cmd, log, REPO_OF_SCRIPT, dict(os.environ), self.o.silence_minutes)
        secs = time.monotonic() - start
        if code is None:
            hung = f"no output for {self.o.silence_minutes:g} min, stopped. Log: {log}"
            self.run.add("app build", "HUNG", hung, secs)
            return
        if code != 0:
            self.run.add("app build", "FAIL", f"exit {code}. Log tail:\n{tail(log, 25)}", secs)
            return
        text = log.read_text(encoding="utf-8", errors="replace")
        mem = list(
            dict.fromkeys(
                f"{m.group(1)} {m.group(2)} B"
                for m in re.finditer(r"^\s*(FLASH|RAM):\s+(\d+)\s+B", text, re.M)
            )
        )
        warnings = sum(1 for line in text.splitlines() if "warning:" in line)
        detail = f"{', '.join(mem)}; {warnings} compiler warnings"
        self.run.add("app build", "PASS", detail, secs)

    def checks(self) -> None:
        if self.repo is None:
            return
        app_built = self.run.passed("app build")
        if app_built and not self.o.app_args:
            self.repo_script("size budget", "firmware/tools/size_budget.py", [str(self.app_export)])
        elif app_built:
            reason = "the budget is for the default image; app arguments changed it"
            self.run.add("size budget", "SKIP", reason, 0)
        roots = [str(p) for p in (self.work / n for n in ("p", "t", "r")) if p.exists()]
        if app_built:
            roots += ["--symbols", str(self.app_export / "kconfig_symbols.txt")]
        if roots:
            self.repo_script("CONFIG_ references", "firmware/tools/kconfig_refs.py", roots)
        else:
            self.run.add("CONFIG_ references", "SKIP", "no build folder from this run", 0)
        if not self.o.no_format:
            self.repo_script("comments", "firmware/tools/comment_ratchet.py", [])

    def format_check(self) -> None:
        if self.o.no_format:
            return
        if self.repo is None:
            reason = "not a git checkout; the check runs on git ls-files"
            self.run.add("format", "SKIP", reason, 0)
            return
        start = time.monotonic()
        format_yml = self.repo / ".github" / "workflows" / "format.yml"
        want = pinned_value(format_yml, r"clang-format==([\d.]+)")
        clang_format = self.o.clang_format or shutil.which("clang-format")
        if not clang_format:
            reason = "clang-format not found. Pass --clang-format or set HS_CLANG_FORMAT."
            self.run.add("format", "FAIL", reason, 0)
            return
        have = subprocess.run(
            [clang_format, "--version"], capture_output=True, text=True
        ).stdout.strip()
        if want and want not in have:
            self.run.add(
                "format", "FAIL", f"CI pins clang-format {want}, but {clang_format} is: {have}", 0
            )
            return
        files = git(self.repo, "ls-files", "*.c", "*.cpp", "*.h", "*.hpp").stdout.splitlines()
        done = subprocess.run(
            [
                clang_format,
                "--dry-run",
                "--Werror",
                "--style=file",
                "--fallback-style=none",
                *files,
            ],
            cwd=self.repo,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        secs = time.monotonic() - start
        if done.returncode != 0:
            first = "\n".join(done.stdout.splitlines()[:20])
            detail = f"{len(files)} files, exit {done.returncode}:\n{first}"
            self.run.add("format", "FAIL", detail, secs)
        else:
            version = re.sub(r".*version\s+", "", have)
            self.run.add("format", "PASS", f"{len(files)} files clean with {version}", secs)

    def flash(self) -> None:
        start = time.monotonic()
        cmd = [sys.executable, "-m", "ci.tools.flash", "--toolchain", str(self.toolchain)]
        if self.o.app_args:
            cmd.append("--bench")
        env = dict(os.environ)
        env["HS_DK_SERIAL"] = str(self.dk_serial)
        env["PYTHONPATH"] = str(REPO_OF_SCRIPT)
        p = subprocess.Popen(
            cmd,
            cwd=REPO_OF_SCRIPT,
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        out: list[str] = []
        stream: IO[str] | None = p.stdout
        assert stream is not None
        for line in stream:
            out.append(line.rstrip("\n"))
            print(line, end="", flush=True)
        code = p.wait()
        secs = time.monotonic() - start
        flashing = next((line for line in out if line.startswith("Flashing ")), None)
        summary = (
            flashing.removeprefix("Flashing ") if flashing else str(self.app_export / "merged.hex")
        )
        if code != 0:
            last = "\n".join(out[-10:])
            self.run.add("flash app", "FAIL", f"{flash_failure(out, code)}\n{last}", secs)
        else:
            self.run.add("flash app", "PASS", f"ci/flash.sh: {summary}", secs)

    def verify(self) -> int:
        source, head, dirty = self.resolve()
        self.work.mkdir(parents=True, exist_ok=True)
        with work_lock(self.work):
            (self.work / "summary.md").unlink(missing_ok=True)
            self.copy = self.work / "firmware"
            on_dk = ""
            if self.dk_serial:
                on_dk = f" with DK {self.dk_serial}" + (
                    f" on {self.dk_port}" if self.dk_port else ""
                )
            changes = " with uncommitted changes" if dirty else ""
            print(f"Verifying {source} at {head}{changes} in {self.work}{on_dk}")
            print(f"NCS {self.ncs}, toolchain {self.toolchain}", flush=True)

            self.copy_source(source)
            self.west_env = toolchain_env(self.toolchain, dict(os.environ))

            if not self.o.no_app and not self.run.failed:
                self.app_build()
            if self.o.pre_build and not self.o.no_tests and not self.run.failed:
                self.twister("suites build-only", self.work / "p", self.o.scenarios, True)
            if not self.o.no_tests and not self.run.failed:
                step = "suites build-only" if self.o.build_only else "suites on DK"
                bad = self.twister(step, self.work / "t", self.o.scenarios, self.o.build_only)
                retry = self.o.retry_flash_timeout and self.run_device
                if retry and bad is not None and flash_timeouts_only(bad):
                    names = [s.name for s in bad]
                    step = "suites retry after flash timeout"
                    self.twister(step, self.work / "r", names, False)
            self.checks()
            self.format_check()
            if self.o.flash_app and not self.run.failed:
                self.flash()

            source_line = f"{source} at {head}" + (" (uncommitted changes)" if dirty else "")
            md = summary_markdown(self.run.results, source_line)
            (self.work / "summary.md").write_text(md, encoding="utf-8", newline="\n")
            print()
            print(md, end="")
        return 1 if self.run.failed else 0


def env_path(name: str) -> Path | None:
    value = os.environ.get(name)
    return Path(value) if value else None


def parse_args(argv: Sequence[str]) -> Options:
    args = list(argv)
    app_args: list[str] = []
    if "--" in args:
        cut = args.index("--")
        args, app_args = args[:cut], args[cut + 1 :]
    p = argparse.ArgumentParser(
        prog="ci/verify.sh",
        description=(
            "Build the app in Docker, run every ztest suite on the nRF52840 DK, then the size "
            "budget, CONFIG_ references, comment ratchet and format checks. "
            "Arguments after -- go to the app build as CMake arguments."
        ),
    )
    p.add_argument(
        "--source", type=Path, help="firmware folder (default: firmware/ of this checkout)"
    )
    p.add_argument("--work", type=Path, default=env_path("HS_WORK"), help="short work folder")
    p.add_argument(
        "--scenario",
        action="append",
        default=[],
        help="run only this suite, e.g. hs.record; repeat it or separate with commas",
    )
    p.add_argument("--no-app", action="store_true", help="skip the app build")
    p.add_argument("--pre-build", action="store_true", help="build every suite before the DK run")
    p.add_argument("--build-only", action="store_true", help="build the suites, do not use the DK")
    p.add_argument("--no-tests", action="store_true", help="skip the suites")
    p.add_argument("--no-format", action="store_true", help="skip the comment and format checks")
    p.add_argument("--flash-app", action="store_true", help="flash the app build at the end")
    p.add_argument(
        "--retry-flash-timeout",
        action="store_true",
        help="run the failed suites again when every failure was a flash timeout",
    )
    p.add_argument(
        "--silence-minutes",
        type=float,
        default=15,
        help="stop a step that prints nothing for this long and mark it HUNG",
    )
    p.add_argument("--dk-serial", default=os.environ.get("HS_DK_SERIAL"))
    p.add_argument("--dk-port", default=os.environ.get("HS_DK_PORT"))
    p.add_argument("--ncs-root", type=Path, default=dk.default_ncs_root())
    p.add_argument("--ncs", type=Path, default=env_path("HS_NCS"))
    p.add_argument("--toolchain", type=Path, default=env_path("HS_TOOLCHAIN"))
    p.add_argument("--clang-format", default=os.environ.get("HS_CLANG_FORMAT"))
    n = p.parse_args(args)
    return Options(
        source=n.source,
        work=n.work,
        scenarios=split_scenarios(n.scenario),
        app_args=app_args,
        no_app=n.no_app,
        pre_build=n.pre_build,
        build_only=n.build_only,
        no_tests=n.no_tests,
        no_format=n.no_format,
        flash_app=n.flash_app,
        retry_flash_timeout=n.retry_flash_timeout,
        silence_minutes=n.silence_minutes,
        dk_serial=n.dk_serial,
        dk_port=n.dk_port,
        ncs_root=n.ncs_root,
        ncs=n.ncs,
        toolchain=n.toolchain,
        clang_format=n.clang_format,
    )


def main(argv: Sequence[str]) -> int:
    if isinstance(sys.stdout, io.TextIOWrapper):
        sys.stdout.reconfigure(errors="replace")
    opts = parse_args(argv)
    try:
        return Verifier(opts).verify()
    except (VerifyError, RuntimeError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
