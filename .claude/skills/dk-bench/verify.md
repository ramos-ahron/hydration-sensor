# How firmware changes are verified

Every check below is a command with an output that can fail.
A green build alone does not count as verification.

## The layers

| Layer                           | What it proves                                                       | Tool                                      |
| ------------------------------- | -------------------------------------------------------------------- | ----------------------------------------- |
| 1. App build                    | The default image compiles with `-Werror` and fits its size budget   | `west build`, `size_budget.py`            |
| 2. Unit tests                   | Each ztest suite passes: on `native_sim` in CI and Docker, on the DK | `west twister`                            |
| 3. Format and comments          | The code matches `.clang-format` and has no comments                 | clang-format, `comment_ratchet.py`        |
| 4. Build-configuration checks   | Hooks and options exist only in the builds they belong to            | `kconfig_refs.py`, `nm`, forced `-D` builds |
| 5. Flash and shell              | The app boots, and its behaviour holds on the board                  | `ci/flash.ps1`, the `hs` shell            |
| 6. Laptop as BLE central        | Records reach the laptop and decode                                  | `firmware/tools/ble_decode.py`            |
| 7. Host harnesses and mutations | A claim such as "same bytes" or "this test can fail" holds           | small C or Python programs, edited copies |
| 8. Documents and CI files       | Diagrams parse, and workflows and scripts pass their linters         | PlantUML `-syntax`, `/check`              |
| 9. Linux-only analysis          | No sanitizer report, clang-tidy report or fuzzer crash               | `ci/linux-docker.sh`                      |

A change uses the layers that its tier and its claim need.
A comment-only change stops after layers 1 to 3.
A change to what the device does also goes through layer 5 or 6.

## ci/verify.ps1: layers 1 to 3 in one command

`ci/verify.ps1` runs on Windows PowerShell 5.1 with Docker Desktop and the nRF Connect SDK installed.
It builds the app in Docker with `ci/linux.ps1 build -p always`, copies `firmware/` to a short folder, builds and runs every suite on the DK from that copy, checks the image size and the `CONFIG_` references, runs the comment ratchet and the CI format check, and prints one summary.
The Docker build and the copy both use the working tree as it is, including uncommitted changes.

```powershell
.\ci\verify.ps1
```

From Git Bash: `powershell -NoProfile -File ci/verify.ps1`.

A full run took about 9 minutes on the reference laptop (2026-12-05): 2 for the app build and 7 for 10 suites on the DK.

### What it finds by itself

| Setting          | Found from                                                                | Override                          |
| ---------------- | ------------------------------------------------------------------------- | --------------------------------- |
| Firmware folder  | `firmware/` in the git checkout that holds the script; the app build needs exactly that folder | `-Source` with `-NoApp` |
| NCS version      | `NCS_VERSION` in `.github/workflows/build.yml`                            |                                   |
| NCS install root | `C:\ncs`                                                                  | `-NcsRoot`, `HS_NCS_ROOT`         |
| West workspace   | `<root>\<version>`                                                        | `-Ncs`, `HS_NCS`                  |
| Toolchain        | the bundle that `<root>\toolchains\toolchains.json` lists for the version | `-Toolchain`, `HS_TOOLCHAIN`      |
| Work folder      | `<root>\tmp\v`                                                            | `-Work`, `HS_WORK`                |
| DK serial        | the only nRF52840 DK that `ci/dk.ps1` finds (`nrfutil`, else `nrfjprog`)  | `-DkSerial`, `HS_DK_SERIAL`       |
| DK shell port    | the J-Link CDC port of that DK on USB interface `MI_00` (VCOM0)           | `-DkPort`, `HS_DK_PORT`           |
| clang-format     | `clang-format` on PATH, checked against the version `format.yml` pins     | `-ClangFormat`, `HS_CLANG_FORMAT` |

With more than one DK connected, pass `-DkSerial`.
`-SelfTest` checks the toolchain, version and port lookups without the board.

### Options

| Option                                      | What it does                                                                                                         |
| ------------------------------------------- | -------------------------------------------------------------------------------------------------------------------- |
| `-Scenario hs.record,hs.uplink`             | Runs only these suites. The default is every suite.                                                                  |
| `-BuildOnly`                                | Builds the suites with `--build-only` and does not use the DK.                                                       |
| `-PreBuild`                                 | Builds every suite before the device run. Use it after a merge with conflicts: it finds a link error without the DK. |
| `-RetryFlashTimeout`                        | Runs the failed suites once more when every failure was a flash timeout. The summary keeps both results.             |
| `-FlashApp`                                 | Flashes the Docker build at the end with `ci/flash.ps1`, using the `nrfutil` of the toolchain it resolved: sector erase, verify, reset pin enabled, pin reset. With `-AppArgs` it allows a bench image. |
| `-AppArgs '-DEXTRA_CONF_FILE=prj_bench.conf'` | Passes CMake arguments to the app build. Quote each one: PowerShell splits an unquoted argument that starts with `-` at its first dot. |
| `-NoApp`, `-NoTests`, `-NoFormat`           | Skips that step.                                                                                                     |
| `-SilenceMinutes 15`                        | How long a step can print nothing before the script stops it and marks it HUNG.                                      |

### Typical runs

| Goal                                                                  | Command                                             |
| --------------------------------------------------------------------- | --------------------------------------------------- |
| Check a change before you commit it                                   | `verify.ps1`                                        |
| Check a merge that had conflicts, then leave the merged app on the DK | `verify.ps1 -PreBuild -RetryFlashTimeout -FlashApp` |
| Check that everything builds when the DK is busy or missing           | `verify.ps1 -BuildOnly`                             |
| Run one suite again after a test fix                                  | `verify.ps1 -NoApp -NoFormat -Scenario hs.uplink`   |

### Result

The script prints a table with one row per step: PASS, FAIL, HUNG or SKIP, the seconds, and the detail (FLASH and RAM, warnings, passed/total per suite, or the failure reason).
The same table goes to `summary.md` in the work folder.
The exit code is 0 only when no step failed or hung.
A failed or hung step stops the remaining build and test steps; the format check still runs.
The logs stay in the work folder: `app-build.log` for the app build, `t.log` for the device run, `p.log` and `r.log` for the optional passes.

### Why it works the way it does

- It builds the app in Docker, because a pristine Docker build is about 3 times faster than a Windows build and gives the same `zephyr.bin` (`docs/OPERATIONS.md` O12 and O14).
  The suites still build on Windows, because twister flashes them from their build folders, and a Docker build folder holds Linux paths.
- It builds the suites in a short copy because the repo path breaks Windows MAX_PATH ("opening dependency file ... .obj.d"), and a long output folder can hang the assembler. Keep folder names short.
- It sets the toolchain environment from `environment.json` and sets `PYTHONHOME` to the toolchain's `opt\bin`. Without that, the toolchain Python loads the user's own Python and fails with "class must define a '_type_' attribute".
- It finds clang-format before it puts the toolchain on PATH, because the toolchain's clang-format 17 cannot read `.clang-format`. It restores the user's Python variables for the format step, because the pip clang-format launcher needs them.
- Device runs use `--pinreset`. The app's hardware watchdog survives the soft reset that `west flash` does, so without a pin reset the first suite is reset and its output spills into the next ("Testsuite mismatch", "RunID mismatch").
- `$ErrorActionPreference` is `Continue`, because Windows PowerShell turns any stderr line of a native tool into a terminating error. Each step checks exit codes itself.
- Git Bash passes both `HOME` and `Home` to a child process, and Windows PowerShell 5.1 then fails in `Start-Process`. The script keeps one of each name, with the Windows path.
- It holds `verify.lock` open in the work folder, so a second run in the same folder stops at once with exit code 1. Windows closes the file when the process dies, so a killed run leaves no stale lock.
- It deletes the old `summary.md` when it starts, so a `summary.md` always comes from the last run that finished.

### The size budget and the `CONFIG_` check

- `firmware/tools/size_budget.py` measures the default image as the linker's memory report does (the `FLASH:` and `RAM:` lines of the build) and fails when either is over `firmware/size_budget.json`.
  A change that makes the image bigger than the budget runs `size_budget.py --update <build>` and commits the new budget, so the growth shows in the diff.
  The step is skipped when `-AppArgs` changes the image.
- `firmware/tools/kconfig_refs.py` fails when a tracked C, header, CMake or overlay file under `firmware/` names a `CONFIG_` symbol that no Kconfig defines.
  `IS_ENABLED(CONFIG_TYPO)` compiles and is always 0, so nothing else finds the typo.
  A `.conf` file needs no check: the build stops on an undefined symbol there.
  It reads the Kconfig files that each twister build folder read, plus their `.config` for symbols that Kconfig templates generate.
  The Docker app build holds Linux paths, so `ci/linux.sh build` writes the app's symbols to `kconfig_symbols.txt` in the export folder with `kconfig_refs.py --write-symbols`, and `verify.ps1` passes that file with `--symbols`.
  CI runs it on the ARM builds and the `native_sim` builds, so it also knows the `native_sim`-only symbols.

### What it does not do

Layers 4, 6, 7, 8 and 9 and the shell part of layer 5 depend on the change, so you run them by hand.
It does not run `native_sim`; `ci/linux-docker.sh` does (layer 9).

## Layer 4: build-configuration checks

- Test-only hooks live in `firmware/tests/Kconfig.faults`, which only test suites source.
  An app build with such a symbol forced on must stop with "attempt to assign the value 'y' to the undefined symbol" and "Aborting due to Kconfig warnings":

  ```powershell
  west build -p always -b nrf52840dk/nrf52840 <copy>/firmware -d <out> -- -DCONFIG_RECORD_TEST_READ_FAULT=y
  ```

- The default `.config` must not contain the symbol: `grep RECORD_TEST <out>/firmware/zephyr/.config` finds nothing.
- The default image must not contain a bench or test hook. Run the `nm` step of `.github/workflows/build.yml` with `bash -e` against the default build (exit 0) and the bench build (exit 1). The bench run proves that the check can fail.
- A symbol that the linker drops can make an `nm` check pass while the hook is compiled in. `record_inject_fault` is inlined into `cmd_fault`, so the check also matches `cmd_fault`, anchored to `storage/record.c`.
- Other builds: enum names off (`-DCONFIG_FSM_ENUM_STRINGS=n`) and shell off (`-DCONFIG_SHELL=n`) must build.
- A change that claims "no behaviour change" compares images: equal `zephyr.bin` SHA-256 proves it; else `nm -S` shows which symbols changed size, and the report explains each one.

## Layer 7: host harnesses and mutations

- A harness is a small program in the session scratchpad, never in the repo, that compiles firmware code on the host, for example to compare the bytes of old and new `packet.c` over many inputs.
- A new test is trusted only after it has failed once: break the rule it guards in the short copy, never in the repo, run the suite, record which cases failed, and copy `firmware/` again.
- When the order of two effects is not observable at the test seam, say so instead of keeping a test that cannot fail.
- Check claims against source with `file:line` before trusting them: Zephyr and NCS under the workspace, and history with `git log -S`, `git blame` and `git show`. Measure a hardware fact on the DK when the docs do not settle it.

## Layer 8: documents and CI files

- `docs/state_machine.puml`: `java -jar <plantuml.jar> -syntax docs/state_machine.puml` must report the states with no error. The jar comes with the VS Code PlantUML extension.
- `.github/workflows/*.yml`: `/check` runs actionlint and zizmor. Run a new step's `run` text with `bash -e` against local builds.

## Layer 9: ci/linux-docker.sh

`bash ci/linux-docker.sh <task>` builds the image from `ci/Dockerfile` only when the image's `hs.dockerfile` label is not the SHA-256 of `ci/Dockerfile`, then runs `ci/linux.sh <task>` in a container.
CI runs the same `ci/linux.sh` tasks, so a local pass means the same commands passed.
The container mounts the repo read-only; the NCS workspace and the build output stay in the Docker volumes `hs-ncs` and `hs-out`.

| Task              | What it runs                                                       | Time on the reference laptop |
| ----------------- | ------------------------------------------------------------------ | ---------------------------- |
| `setup`           | NCS workspace, pinned tools (`ci/requirements.txt`), ARM toolchain | once; not timed              |
| `build`           | app build into `hs-out`; `merged.hex`, `zephyr.elf`, `zephyr.map`, `.config` and `kconfig_symbols.txt` in `C:\ncs\tmp\lx\app` | 67 s pristine, 2.2 s with no change (O14) |
| `twister`         | every suite on `native_sim/native/64`                              | 185 s                        |
| `sanitize`        | every suite with ASan, LSan and UBSan                              | 219 s                        |
| `coverage`        | every suite with gcovr; report in `C:\ncs\tmp\lx\coverage`         | 195 s                        |
| `fuzz packet\|log\|report` | one libFuzzer target for 60 s, or the seconds you give             | the build, then 60 s         |
| `tidy`            | app build, then clang-tidy on `firmware/src` through CodeChecker   | not timed                    |

Extra arguments go to twister, for example `bash ci/linux-docker.sh twister -s hs.record`, or to `west build`, for example `bash ci/linux-docker.sh build -p always`.
`build` uses the Zephyr SDK in `SDK_VERSION` of `.github/workflows/build.yml` (0.17.0), the version in the nRF Connect toolchain bundle, so its `zephyr.bin` is the same as a Windows build.
CMake arguments go after `'--'`, each in quotes: `ci/linux.ps1 build '--' '-DEXTRA_CONF_FILE=prj_bench.conf'`.
PowerShell drops an unquoted `--`.
The build folder keeps them, so a later `ci/linux.ps1 build` still makes the bench image.
Run `ci/linux.ps1 build -p always` to return to the default image.
`ci/flash.ps1` refuses an image that has `CONFIG_BENCH_HOOKS` unless you pass `-Bench`.
After a change of `NCS_VERSION` or `SDK_VERSION`, run `ci/linux.ps1 setup` again, then `ci/linux.ps1 build -p always`.
It checks out the new NCS tag in the `nrf` repo and updates the workspace, and it installs a new SDK.
Until then `build` and `tidy` use the old NCS, and stop with a missing Zephyr SDK after an SDK change.
`ci/flash.ps1` flashes that `merged.hex` to the DK from Windows with a sector erase and a read-back verify, then a pin reset.
It uses the `nrfutil` of an nRF Connect toolchain under `C:\ncs\toolchains` (or `HS_NCS_ROOT`), and `nrfjprog` when there is none.
`ci/flash.ps1 -EraseAll` erases the whole chip first, so the Log and the bonds are deleted; with `nrfutil` it takes about 8 s.
The nRF Connect extension cannot flash this build: `west flash` rebuilds first, and the build folder holds Linux paths.
`docs/OPERATIONS.md` O12 has the measurements.
The fuzz corpus stays in `hs-out` between runs, and a crash input is written as `fuzz-crash-<target>-*` there.
The fuzz targets use ASan without UBSan: Zephyr's llvm build puts the UBSan runtime into the partial link, which then fails.

## What this does not cover

- The GitHub Actions workflows themselves run only in CI, after a push. Their steps call the same scripts that run locally.
- `ble_send()` has no test at its own seam: no suite builds `ble_service.c`, because it needs most of the Bluetooth host faked.
- The FAULT path and a real failed watchdog init cannot be triggered from the shell. `tests/fsm` and the `hs.pipeline.wdt_init_fault` scenario cover them with fakes.
- SHUTDOWN current draw has not been measured.
- Stack use is not checked automatically. After a change to a boot step or a thread, flash the app and run `kernel thread stacks`; compare `main` with the 984 B of OPERATIONS.md O15.
