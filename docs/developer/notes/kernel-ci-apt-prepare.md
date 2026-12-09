# Shared APT preparation experiment for Kernel CI

Kernel CI installs the host toolchain and ten RV32 configurations on separate
Ubuntu 26.04 runners. The experiment tested whether one preparation job could
download APT archives for the whole workflow and reduce exposure to slow
package mirrors.

## Method

The preparation job ran `apt-get update` once and downloaded two package sets
with `apt-get install --download-only`. It uploaded each set of `.deb` files
with the runner's `ImageVersion`. The host and RV32 jobs waited for preparation
and then ran in parallel. Each consumer still downloaded and extracted the
artifact and installed its own packages. Installation used the local archives
with empty APT sources. A failed preparation, unavailable artifact, different
image version, or failed local install triggered the existing mirror commands.
Pre-commit and SPDX ran independently.

The comparison used 57 historical Kernel CI runs from November 29 through
December 8, 2026. Across 529 APT jobs, the install-step median was 19 s, p90 was
130 s, and the maximum was 3,963 s. Workflow elapsed time had a median of
196 s and p90 of 4,310 s. The trials report time from the run's start to the
last job's completion. Job-step metadata resolves to seconds and the download
and local-install spans come from their log markers. The earlier
[APT cache experiment](kernel-ci-apt-cache.md) records an independent baseline
and the previous cache result.

## Trials without injected failures

All fourteen jobs passed in each of the five attempts. `Prepare download`
includes the index update and downloads of both package sets. `Upload` is
the sum of the two upload steps. The host and RV32 install steps include the
artifact download, or a mirror fallback when needed.

| Attempt | Workflow | Prepare download | Upload | Host install | RV32 median install | Artifact installs | Mirror jobs |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| [1][normal-1] | 115 s | 7 s | 6 s | 8 s | 20 s | 10/11 | 2 |
| [2][normal-2] | 141 s | 8 s | 6 s | 9 s | 20 s | 10/11 | 2 |
| [3][normal-3] | 246 s | 10 s | 3 s | 36 s | 17 s | 10/11 | 2 |
| [4][normal-4] | 123 s | 7 s | 4 s | 15 s | 17 s | 11/11 | 1 |
| [5][normal-5] | 131 s | 7 s | 7 s | 10 s | 16.5 s | 11/11 | 1 |

The host artifact was 17,068,964 bytes and the RV32 artifact was 62,888,130
bytes in each attempt. Consumer downloads took 0.8–8.5 s. Successful local
installs took 5.3–41.0 s, with no APT mirror transfers in their logs. The host
and RV32 jobs reported LLVM 21.1.8, CMake 4.5.1 and Ninja 1.13.2. The RV32
jobs reported QEMU 10.2.1. These match the earlier baseline.

Preparation used image `20261129.15.1` in every attempt. One RV32 runner
used `20261207.23.1` in each of the first three attempts. Release, MinSizeRel,
and MinSizeRel with LTO each recovered through the mirror, giving two
mirror-using jobs in each affected run.

## Forced fallback trials

Each trial injected one fault and checked the warning and mirror installation
in all eleven APT consumers. All fourteen jobs, including the consumers'
builds and tests, passed in each run. The temporary changes were removed from
the proposed workflow.

| Injected fault | Consumers that recovered | CI |
| --- | ---: | ---: |
| [Package preparation exited before downloading][prepare-fail] | 11/11 | 14/14 |
| [Consumers requested an unavailable artifact][artifact-missing] | 11/11 | 14/14 |
| [Artifacts identified a different runner image][image-mismatch] | 11/11 | 14/14 |
| [Each artifact contained an invalid `.deb`][offline-fail] | 11/11 | 14/14 |

## Compatibility follow-up

The three image-version fallbacks downloaded 95, 85, and 95 packages from
the mirror. Each package's name, architecture, and version also appeared in
the corresponding preparation log. The image-version check had rejected
those artifacts before APT checked their dependencies.

The second prototype compared the Ubuntu release, the native architecture,
and APT's effective package-index architectures. This includes Ubuntu's
CPU-specific package variants. It then simulated installation using empty
sources and ran the real local installation with the same guards against
package removals and downgrades. The image version was recorded for diagnosis.

| Attempt | Workflow | Prepare download | Upload | RV32 artifact bytes | Artifact installs | Mirror jobs |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [1][compat-1] | 213 s | 12 s | 7 s | 54,569,669 | 1/11 | 11 |
| [2][compat-2] | 123 s | 8 s | 6 s | 62,888,275 | 11/11 | 1 |
| [3][compat-3] | 174 s | 13 s | 12 s | 54,569,669 | 4/11 | 8 |
| [4][compat-4] | 128 s | 7 s | 6 s | 62,888,275 | 11/11 | 1 |
| [5][compat-5] | 141 s | 7 s | 5 s | 62,888,275 | 11/11 | 1 |

All fourteen jobs passed in each attempt. The consumers completed 38 local
installs without APT mirror transfers, including six on a different image
version from the prepare runner. The tool versions matched the first trials.
Attempts 1 and 3 had 17 fallbacks for missing QEMU dependencies, including
`libpmem1` or `librdmacm1t64`. The prepare runner's download-only transaction
included fewer packages on those runs. It skips dependencies available on
that runner, which can leave gaps for consumers even on the same image version.

The follow-up also exercised all four fallback branches again. The platform
trial supplied metadata for a different Ubuntu release. The offline trial
supplied a valid test package with an unavailable dependency and checked for
APT's dependency error before the mirror installation.

| Follow-up fault | Consumers that recovered | CI |
| --- | ---: | ---: |
| [Preparation failure][compat-prepare] | 11/11 | 14/14 |
| [Unavailable artifact][compat-artifact] | 11/11 | 14/14 |
| [Incompatible platform][compat-platform] | 11/11 | 14/14 |
| [Unsatisfiable offline dependency][compat-offline] | 11/11 | 14/14 |

In the preparation-failure trial, one RV32 job took 1,345 s to install its
packages from the mirror. The workflow finished in 1,405 s.

## Decision

Keep the existing Kernel CI installation steps. The compatibility check
allowed cross-image reuse, and three of the five follow-up trials used the
mirror from only the prepare job. A bundle generated from the prepare runner's
installed packages did not provide consistent dependency coverage. The median
workflow time was 131 s in the first set and 141 s in the compatibility set,
with a historical median of 196 s. These samples are too small to estimate
the effect on rare slow runs.

[normal-1]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48335111552/attempts/1
[normal-2]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48335111552/attempts/2
[normal-3]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48335111552/attempts/3
[normal-4]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48335111552/attempts/4
[normal-5]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48335111552/attempts/5
[prepare-fail]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48338530887
[artifact-missing]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48338641188
[image-mismatch]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48338760800
[offline-fail]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48338896536
[compat-1]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48342167856/attempts/1
[compat-2]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48342167856/attempts/2
[compat-3]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48342167856/attempts/3
[compat-4]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48342167856/attempts/4
[compat-5]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48342167856/attempts/5
[compat-prepare]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48345469763
[compat-artifact]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48345603860
[compat-platform]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48345715630
[compat-offline]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/48345824711
