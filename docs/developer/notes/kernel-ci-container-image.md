# Container image experiment for Kernel CI

Can Kernel CI take its build tools from a prebuilt container image instead of
APT? Yes: in three trials the median setup time of the host and of the RV32
jobs met the 60 s target, and all 39 jobs passed.

Kernel CI runs the host tests and ten RV32 configurations on separate Ubuntu
26.04 runners. Each runner previously installed its build tools from APT.
The container experiment moved those tools into a prebuilt image and pinned
both jobs to the same GHCR (GitHub Container Registry)
digest. Pre-commit and SPDX kept their runner
environment.

## Measurement

The step durations come from GitHub Actions job metadata. The baseline
measures each job's APT install step. The container trials measure
`Initialize containers`, which includes pulling the image and starting
the job container.

| Run                                | Host setup | RV32 median setup | RV32 setup range |    CI |
| ---------------------------------- | ---------: | ----------------: | ---------------: | ----: |
| [Baseline on main][baseline]       |       10 s |            21.5 s |      17 to 460 s | 13/13 |
| [Container attempt 1][container-1] |       24 s |              30 s |       24 to 39 s | 13/13 |
| [Container attempt 2][container-2] |       23 s |            22.5 s |       17 to 26 s | 13/13 |
| [Container attempt 3][container-3] |       31 s |            31.5 s |       25 to 35 s | 13/13 |
| All container samples              |       24 s |              27 s |       17 to 39 s | 39/39 |

The three host samples ranged from 23 to 31 s. The RV32 statistics pool
thirty samples. Both medians met the 60 s target. In the earlier
[APT cache experiment](kernel-ci-apt-cache.md), the host generally took
10 to 20 s and the pooled RV32 median was 19 s.

## Test coverage and tools

All three trials matched the latest `main` run's CTest registration. The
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
in the same job that [published it to GHCR][publish].

## Operating the workflow

The host and RV32 jobs pull their tools as the GHCR image and clone Unity from
GitHub through CMake FetchContent. Routine jobs do not contact the Ubuntu
mirror, which is expected to avoid delays like the 16-minute APT download in the
[APT cache experiment](kernel-ci-apt-cache.md#a-slow-download). Three runs
measure typical startup only and leave rare container pull delays unmeasured.

Keep the image version referenced by `kernel-ci.yml` publicly accessible.
Deleting that version or restricting its visibility would make all host and
RV32 jobs fail when pulling the image. To update the toolchain, change the
Dockerfile through a smoke-tested pull request, publish the new image from
`main`, and update both digest references in a follow-up pull request.

[baseline]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48822293519
[container-1]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48824192633/attempts/1
[container-2]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48824192633/attempts/2
[container-3]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48824192633/attempts/3
[publish]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48822293047/attempts/2
