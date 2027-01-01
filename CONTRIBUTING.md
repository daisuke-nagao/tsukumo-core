# Contributing to tsukumo-core

Thank you for helping. This page tells you how to set up the repository, check
a change and submit it. For a large change, open an issue first so that you and
the maintainer can agree on the approach before you write it. The
[Contributing section of the README](README.md#contributing) states the license
your contribution is under. Please read the [Code of Conduct](CODE_OF_CONDUCT.md)
for repository interactions.

## Set up

To build the kernel, follow [Build](README.md#build) in the README. To build and
run the tests, follow [Building and running the tests](docs/developer/testing.md):

- [Run the QEMU tests](docs/developer/testing.md#run-the-qemu-tests) runs the
  tests on QEMU with CTest.
- [Run the PC unit tests](docs/developer/testing.md#run-the-pc-unit-tests)
  builds and runs the tests that need no QEMU and no RISC-V toolchain.

The repository checks formatting with [pre-commit](https://pre-commit.com),
which needs Python. Install it once per clone, in a virtual environment. On
Windows, run:

```shell
python -m venv .venv
.venv\Scripts\python -m pip install -r requirements.txt
.venv\Scripts\pre-commit install
```

On Linux or macOS, replace `.venv\Scripts\` with `.venv/bin/`.

The hooks do the following:

- check whitespace, line endings, file ends, YAML, JSON and XML syntax, and
  large files;
- format C and C++ with clang-format, and CMake files with cmake-format;
- run `reuse lint`, which fails when a file has no license and copyright
  information;
- lint Markdown with markdownlint-cli2 (`.markdownlint-cli2.yaml`), which downloads Node.js on first use.

After `pre-commit install`, the hooks run on every `git commit`. The first
commit downloads the hooks, so it needs network access. If a hook changes a
file, the commit stops: stage the change and commit again.

## Continuous integration

GitHub Actions runs for pull requests and pushes to `main`. Its checks cover
the `host` tests with AddressSanitizer and UndefinedBehaviorSanitizer, the eight
RISC-V optimization and LTO presets (`debug`, `release`, `relwithdebinfo` and
`minsizerel`, each with its `-lto` variant) with instruction-count
clock shift 5 and host-clock runs, interrupt-completion traces, the
`debug-const-off` preset (`debug` with `TKERNEL_CHECK_CONST` off and warnings as
errors, checked by `test/check_const_off_build.py`), the
`debug-isr-stack-check-off` preset (`debug` with `TKERNEL_CHECK_ISR_STACK` off;
the CTest registration check makes sure the interrupt-stack guard suites are
absent there and present in every other RV32 preset), the `debug-fpu` and
`release-lto-fpu` presets (with `TKERNEL_SUPPORT_FPU` on), the `debug-rv64` and
`release-lto-rv64` presets (the kernel for RV64), the `debug-rv64-fpu` and
`release-lto-rv64-fpu` presets (both), and pre-commit hooks across all files. See
[Building and running the tests](docs/developer/testing.md) for test details and
local build commands.

To inspect a failure, open the pull request's **Checks** (or the repository's
**Actions** page for a push), select the failed workflow run and job, then
expand the failed step. Build output and CTest's `--output-on-failure` output
show the command and failing test. Reproduce locally with the matching command
from the testing guide: use `ctest --preset host` for host failures; for an
RV32 or RV64 failure, configure and build the named preset with
`-DQEMU_ICOUNT_SHIFT=5`, then run CTest in `build/<preset>` with
`--output-on-failure --no-tests=error`. This runs the shift-5 tests, host-clock
tests and registered completion traces. For formatting or lint failures,
install the hooks as above and run `pre-commit run --all-files`.

## Make a change

1. Start a branch from `main`. The branch name is up to you.
2. Keep one concern in one pull request.
3. If the change alters behavior, add a test with it. For a bug fix, add a test
   that fails before the fix. Changes to documentation or formatting need no
   test.
4. Before you open the pull request, build the tests as
   [Building and running the tests](docs/developer/testing.md) describes,
   because `ctest` runs only what is already built. Use the `host` preset for
   the PC tests and the `debug` preset for the QEMU tests.
5. From the root of the repository, run both sets of tests:
   - the PC tests: `ctest --preset host`
   - the QEMU tests:
     `ctest --test-dir build/debug --output-on-failure --no-tests=error`

   If CMake did not find QEMU when it configured the build, it registers no
   QEMU tests, and `--no-tests=error` makes the second command fail.
6. If the change alters the kernel, the tests or the build, add one line to
   [CHANGELOG.md](CHANGELOG.md) under `## [Unreleased]`, below each heading
   that fits (Added, Changed, Removed or Fixed). A change to documentation
   alone needs none.

### APIs that accept TSK_SELF

When you add an API that accepts `TSK_SELF`, the alias for the calling task:

- Check the API's specification for whether it accepts `TSK_SELF`, which
  contexts may call it and the order of the errors.
- Never treat an ISR, or a missing current task, as the caller's own task.
- Tell task context apart with the kernel's common ISR check, not with the
  interrupt-enable flag (`MIE`).
- Check separately that a current task exists and that the API is allowed in
  the calling context.

`tk_sta_tsk`, `tk_wup_tsk`, `tk_rel_wai`, `tk_del_tsk`, `tk_ter_tsk`,
`tk_sus_tsk`, `tk_rsm_tsk` and `tk_frsm_tsk` do not accept `TSK_SELF`. They
refuse 0 from a task with `E_OBJ`, as a request on the calling task, and with
`E_ID` from an ISR or before the first task, as the reference implementation
does. `tk_get_reg`, `tk_set_reg`, `tk_get_cpr` and `tk_set_cpr` refuse 0 from a
task with `E_OBJ` too, but return `E_CTX` from an ISR before they look at the ID. `td_get_reg` and
`td_set_reg` give `E_OBJ` from a task and `E_ID` from an ISR.

## License headers

Put an SPDX header at the top of every new source file, as the existing files
have. Markdown, YAML and JSON files need none: [REUSE.toml](REUSE.toml) gives
them the MIT License by extension. For any other format that cannot hold a
header, add its path to `REUSE.toml`.

Submit only material you have the right to contribute under the MIT policy
stated in the README. For third-party material, confirm its terms allow
inclusion and retain any required attribution, copyright and license notices.
Retaining notices alone does not grant permission; submitting a contribution
does not automatically relicense third-party material or transfer its copyright.

Kernel CI writes an SPDX document of the repository files and the Unity test
dependency. It keeps the document as the `spdx-document` artifact of each run.
To write it yourself, run these commands with [uv](https://docs.astral.sh/uv/):

```sh
mkdir -p build/spdx
uv run --no-project --with "reuse[charset-normalizer]==6.2.0" reuse spdx -o build/spdx/reuse.spdx
uv run --no-project python test/spdx_document.py write build/spdx/reuse.spdx test/unity.cmake build/spdx/tsukumo-core.spdx
uv run --no-project --with "spdx-tools==0.8.5" pyspdxtools -i build/spdx/tsukumo-core.spdx
uv run --no-project python test/spdx_document.py check build/spdx/tsukumo-core.spdx test/unity.cmake
```

The documents go to `build/spdx`, which Git ignores, so that they are never
committed. When you change `GIT_TAG` of Unity in `test/unity.cmake`, read the
license of that release and add it to `REVIEWED_UNITY_LICENSES` in
`test/spdx_document.py`; until then `write`, `check` and the CI job fail. The
SPDX document and the tests of the Pico 2 W images (`pico2w-tasks-*`,
`pico2w-xh3irq-image`, `pico2w-xh3irq-depth-image`, `pico2w-ptimer-image`,
`pico2w-regression-image`, `qemu-pico2w-regression`) and of their tools need uv:
CMake registers those tests only where it finds `uv`. CI installs uv and fails
if any of those tests is not registered. The check in `git commit` runs in the
environment that pre-commit builds.

## Commit messages

The maintainer recommends the form `type(scope): subject`, for example
`fix(idle): halt the idle task with wfi instead of spinning`. Use the body to
say why you made the change: the problem and the reason for the approach.

## Pull requests

In the description, say what the change does and why, and which tests you ran.
The maintainer decides how a pull request is merged.
