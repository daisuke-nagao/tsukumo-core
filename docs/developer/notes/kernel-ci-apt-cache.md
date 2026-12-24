# APT cache experiment for Kernel CI

Does caching the APT package archives shorten tool installation in Kernel CI?
This experiment found no repeatable improvement, so the project keeps the
existing APT workflow (see [results and decision](#results-and-decision)).

Kernel CI installs build tools on Ubuntu 26.04 for the host job and nine
RV32 configurations. The pre-commit job uses Python tooling and is outside
this experiment.

## Baseline

These successful runs used the existing workflow. Install durations come from
job-step metadata. Archive download times come from the elapsed time that APT
reports after fetching the packages.

| Main run                              | Host install | Median RV32 install | RV32 install range | Archive download observation                          |
| ------------------------------------- | -----------: | ------------------: | -----------------: | ----------------------------------------------------- |
| [December 4, later run][dec4-late]    |         10 s |                19 s |         15 to 45 s | Mostly 1 to 5 s, up to 20 s for 54.6 MB               |
| [December 4, earlier run][dec4-early] |         20 s |                19 s |         15 to 34 s | 1 to 3 s                                              |
| [December 3][dec3]                    |         17 s |                27 s |        16 to 208 s | Mostly 1 to 14 s, with one 194 s download for 62.9 MB |

The pooled medians for all 27 RV32 jobs were 19 s for tool installation,
10 s for configure and build, and 24 s for tests. APT index updates usually
took about 3 to 5 s. Unpacking and configuring the RV32 packages, including
triggers, typically took about 5 to 15 s. The timestamps resolve to whole seconds
and cannot isolate concurrent package transfers.

### A slow download

In [the slow RV32 job][slow-job], the combined tools step took 1,010 s.
The index update took about 3 s and transferred 5.347 MB. APT reported
16 min 38 s to fetch 62.9 MB of package archives at 63.0 kB/s,
followed by about 7 s for unpacking, configuration and triggers. The logs
contain no APT retry warning. These timings make package-archive downloads the
main target for the experiment.

## Comparison method

The experiment measured the whole tool acquisition step, including cache restore
or save. It compared the host and RV32 groups separately, and compared the
runner image and reported tool versions. It used cold runs (no cache entry to
restore), repeated warm runs (the cache restored), uncached controls, and a
forced incomplete-cache run to exercise the APT fallback. It checked the
individual installation steps as well as the elapsed time of the slowest job,
since a single slow job can hold up the workflow.

## Results and decision

The warm runs did not consistently shorten tool installation. For the host, warm
runs took 12 and 16 seconds with the cache, compared with 10 and 9 seconds in
the uncached controls. The warm RV32 medians were 20 and 17 seconds, compared
with 17 and 19 seconds in the controls. A cache hit avoided the APT mirror
download, but the measured time included transferring and extracting the cache
and installing the packages. The small sample gives no reliable estimate of how
often the cache would prevent delays like [the slow download](#a-slow-download)
above.

| Mode                                | Host install | Median RV32 install | RV32 install range | CI    |
| ----------------------------------- | -----------: | ------------------: | -----------------: | ----- |
| [Cold, save][cold-save]             |         13 s |                21 s |         19 to 56 s | 11/11 |
| [Warm 1][warm1]                     |         12 s |                20 s |         15 to 37 s | 11/11 |
| [Warm 2][warm2]                     |         16 s |                17 s |         14 to 22 s | 11/11 |
| [Cold, skip save][cold-no-save]     |         13 s |                22 s |         16 to 27 s | 11/11 |
| [Uncached 1][control1]              |         10 s |                17 s |         15 to 51 s | 11/11 |
| [Uncached 2][control2]              |          9 s |                19 s |         16 to 39 s | 11/11 |
| [Forced incomplete cache][fallback] |         14 s |                20 s |         17 to 43 s | 11/11 |

Each warm run restored the cache for all ten apt jobs. The compressed
archives were 54,699,682 bytes for host and 100,439,512 bytes for RV32.
Before compression, each cache contained about 163 MB of indexes and either
17 MB of host packages or 63 MB of RV32 packages. Nine RV32 jobs share one
key. On the cold save run one of them uploaded the entry and the others
reported a save race.

In the [first fallback attempt][first-fallback], all ten APT installs
recovered using the default APT paths, then measurement failed because it
tried to read a root-owned partial-download directory. After correcting the
measurement, all ten jobs exercised the fallback and all eleven CI jobs
passed.

The experiment used Ubuntu 26.04.1, image version 20261129.15.1. The
reported tools matched across the successful modes, including Clang, LLD and
LLVM 21.1.8, CMake 4.5.1, Ninja 1.13.2 and QEMU 10.2.1.

[cold-save]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/47542795238/attempts/1
[warm1]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/47542795238/attempts/2
[warm2]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/47542795238/attempts/3
[first-fallback]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/47542795238/attempts/4
[fallback]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/47544388215/attempts/1
[cold-no-save]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/47544388215/attempts/2
[control1]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/47544388215/attempts/3
[control2]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/47544388215/attempts/4

[dec4-late]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/47390392377
[dec4-early]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/47380771587
[dec3]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/47138602208
[slow-job]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/46916356296/job/143585312862
