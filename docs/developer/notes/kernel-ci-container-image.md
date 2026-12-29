# Container image experiment for Kernel CI

Can Kernel CI take its build tools from a prebuilt container image instead of
APT? Yes: in three trials the median setup time of the host and of the RV32
jobs met the 60 s target, and all 39 jobs passed.

Kernel CI runs the host tests and ten RV32 configurations on separate Ubuntu
26.04 runners. The baseline of the experiment installs the build tools on each
runner from APT. The container trials take those tools from a prebuilt image,
with both jobs pinned to the same GHCR (GitHub Container Registry) digest.
Pre-commit and SPDX kept their runner environment.

## Measurement

The step durations come from GitHub Actions job metadata. The baseline
measures each job's APT install step. The container trials measure
`Initialize containers`, which includes pulling the image and starting
the job container.

| Run                   | Host setup | RV32 median setup | RV32 setup range |    CI |
| --------------------- | ---------: | ----------------: | ---------------: | ----: |
| Baseline on main      |       10 s |            21.5 s |      17 to 460 s | 13/13 |
| Container attempt 1   |       24 s |              30 s |       24 to 39 s | 13/13 |
| Container attempt 2   |       23 s |            22.5 s |       17 to 26 s | 13/13 |
| Container attempt 3   |       31 s |            31.5 s |       25 to 35 s | 13/13 |
| All container samples |       24 s |              27 s |       17 to 39 s | 39/39 |

The three host samples ranged from 23 to 31 s. The RV32 statistics pool
thirty samples. Both medians met the 60 s target. In the
[APT cache experiment](kernel-ci-apt-cache.md), the host generally took
10 to 20 s and the pooled RV32 median was 19 s.

## Test coverage and tools

All three trials matched the CTest registration of the baseline. The
host registered four tests. Nine RV32 presets registered 136 tests each,
and `debug-isr-stack-check-off` registered 129.

| Tool             | Runner baseline | Ubuntu 26.04 container |
| ---------------- | --------------- | ---------------------- |
| Clang, LLD, LLVM | 21.1.8          | 21.1.8                 |
| QEMU             | 10.2.1          | 10.2.1                 |
| CMake            | 4.5.1           | 4.2.3                  |
| Ninja            | 1.13.2          | 1.13.2                 |

The container's CMake exceeds the project's minimum of 3.22. The image
workflow built the container and passed the host and RV32 Debug smoke tests
in the same job that published it to GHCR.

## Operating the workflow

The host and RV32 jobs pull their tools as the GHCR image and clone Unity from
GitHub through CMake FetchContent. Routine jobs do not contact the Ubuntu
mirror, which is expected to avoid delays like the 16-minute APT download in the
[APT cache experiment](kernel-ci-apt-cache.md#a-slow-download). Three runs
measure typical startup only and leave rare container pull delays unmeasured.

The image has no `uv`. Both jobs install it with the action `astral-sh/setup-uv`,
pinned to a commit, at a fixed version of uv. The action downloads uv from
Astral's mirror, or from GitHub if the mirror fails. `require-checksums` makes the
step fail for a version whose checksum the action does not know, so an update to a
newer uv can need a newer commit of the action too. Change both jobs together.

Keep the image version referenced by `kernel-ci.yml` publicly accessible.
Deleting that version or restricting its visibility would make all host and
RV32 jobs fail when pulling the image. To update the toolchain, change the
Dockerfile through a smoke-tested pull request, publish the new image from
`main`, and update both digest references in a follow-up pull request.
