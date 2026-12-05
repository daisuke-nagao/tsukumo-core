# APT cache experiment for Kernel CI

Kernel CI installs build tools on Ubuntu 26.04 for the host job and nine
RV32 configurations. The pre-commit job uses Python tooling and is outside
this experiment.

## Baseline

These successful runs used the existing workflow. Install durations come from
job-step metadata. Archive download times come from the elapsed time that APT
reports after fetching the packages.

| Main run | Host install | Median RV32 install | RV32 install range | Archive download observation |
| --- | ---: | ---: | ---: | --- |
| [December 4, later run][dec4-late] | 10 s | 19 s | 15–45 s | Mostly 1–5 s, up to 20 s for 54.6 MB |
| [December 4, earlier run][dec4-early] | 20 s | 19 s | 15–34 s | 1–3 s |
| [December 3][dec3] | 17 s | 27 s | 16–208 s | Mostly 1–14 s, with one 194 s download for 62.9 MB |

The pooled medians for all 27 RV32 jobs were 19 s for tool installation,
10 s for configure and build, and 24 s for tests. APT index updates usually
took about 3–5 s. Unpacking and configuring the RV32 packages, including
triggers, typically took about 5–15 s. The timestamps resolve to whole seconds
and cannot isolate concurrent package transfers.

### A slow download

In [the slow RV32 job][slow-job], the combined tools step took 1,010 s.
The index update took about 3 s and transferred 5.347 MB. APT reported
**16 min 38 s** to fetch **62.9 MB** of package archives at **63.0 kB/s**,
followed by about 7 s for unpacking, configuration and triggers. The logs
contain no APT retry warning. These timings make package-archive downloads the
main target for the experiment.

## Comparison method

Measure the whole tool acquisition step, including cache restore or save.
Compare the host and RV32 groups separately, and compare the runner image and
reported tool versions before drawing conclusions. Use repeated cold and warm
runs, an uncached control, and a forced incomplete-cache run to exercise the
APT fallback. Check the individual installation steps as well as the elapsed
time of the slowest job, since a single slow job can hold up the workflow.

[dec4-late]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/47390392377
[dec4-early]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/47380771587
[dec3]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/47138602208
[slow-job]: https://github.com/daisuke-nagao/tsukumo-core/actions/runs/46916356296/job/143585312862
