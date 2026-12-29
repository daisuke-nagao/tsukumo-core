# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

"""Read the log of the regression image (regression.c) and judge it.

    uv run --no-project --with pyserial==<version> run_regression.py <port>
    uv run --no-project --with pyserial==<version> run_regression.py <port> --record <s>
    uv run run_regression.py --run <command> [<argument>...]
    uv run run_regression.py --self-test

The first form waits for the board on a serial port and expects the suites of
the Pico 2 W. --run judges the output of a command (an emulator), which has the
suites without the devices of the RP2350. --record judges nothing: it saves the
log of examples/pico2w-tasks for <s> seconds from its first line. A log from the
port is saved with the time of the PC at each line.

The names of the suites are listed here as well as in the image, because an
image that has lost a suite counts itself as complete.
"""

import argparse
import contextlib
import io
import math
import queue
import re
import subprocess
import sys
import tempfile
import threading
import time
from datetime import datetime
from pathlib import Path

EMULATOR_SUITES = (
    "system-time",
    "task-timer",
    "timer-switch",
    "idle-halt",
    "semaphore",
    "semaphore-wait-release",
    "task-priority",
    "task-event",
    "task-suspend",
    "task-exception",
    "cyclic",
    "alarm",
    "usec",
    "micro-wait",
    "fastlock",
    "mutex",
    "event-flag",
    "regops",
    "interrupt-state",
    "memcpy",
    "cache",
    "wait-context",
)
BOARD_SUITES = (*EMULATOR_SUITES, "xh3irq", "ptimer")

BAUD = 115200
START_LIMIT_S = 120  # From the start of the script to the first line.
END_LIMIT_S = 120  # From BEGIN to END.
AFTER_END_S = 2  # For output that must not come.
# For --run. CTest stops a test after 30 s without a word about the reason.
COMMAND_LIMIT_S = 25
CLOCK_TOLERANCE = 0.01

BEGIN = re.compile(r"BEGIN suites=(\d+)")
TASKS_START = re.compile(r".*tsukumo pico2w tasks")

LINES = {
    "BEGIN": BEGIN,
    "SUITE": re.compile(r"SUITE ([\w-]+) ms=(\d+)"),
    "RUN": re.compile(r"RUN (\w+)"),
    "result": re.compile(r"([\w-]+):\d+:(\w+):(PASS|FAIL|IGNORE)(?::.*)?"),
    "blank": re.compile(r""),
    "rule": re.compile(r"-+"),
    "counts": re.compile(r"(\d+) Tests (\d+) Failures (\d+) Ignored ?"),
    "verdict": re.compile(r"OK|FAIL"),
    "END": re.compile(r"END suites=(\d+) failures=(\d+) ms=(\d+)"),
}
# What may come after a line of each kind.
NEXT = {
    None: ("BEGIN",),
    "BEGIN": ("SUITE",),
    "SUITE": ("RUN",),
    "RUN": ("result",),
    "result": ("RUN", "blank"),
    "blank": ("rule",),
    "rule": ("counts",),
    "counts": ("verdict",),
    "verdict": ("SUITE", "END"),
    "END": (),
}


def judge(lines, suites, check_clock):
    """The reasons to reject a log, none for a good one.

    lines holds pairs of the time when a line came, in s, and its text.
    """
    errors = []
    found = []
    last = None
    suite = case = None
    results = 0
    ends = {}  # Time on the PC and on the board at the first SUITE and at END.
    for number, (when, text) in enumerate(lines, 1):
        kind, match = None, None
        for name, pattern in LINES.items():
            if match := pattern.fullmatch(text):
                kind = name
                break
        if kind is None:
            errors.append(f"line {number} is unknown: {text!r}")
            continue
        if kind not in NEXT[last]:
            errors.append(f"line {number}: {kind} after {last}: {text!r}")
        last = kind

        if kind == "BEGIN":
            if int(match[1]) != len(suites):
                errors.append(f"BEGIN has {match[1]} suites, not {len(suites)}")
        elif kind == "SUITE":
            suite = match[1]
            found.append(suite)
            results = 0
            ends.setdefault("SUITE", (when, int(match[2]) / 1000))
        elif kind == "RUN":
            case = match[1]
        elif kind == "result":
            results += 1
            if match[1] != suite:
                errors.append(f"line {number}: a result of {match[1]} in {suite}")
            if match[2] != case:
                errors.append(f"line {number}: the result of {match[2]}, not {case}")
            if match[3] != "PASS":
                errors.append(f"line {number}: {text}")
        elif kind == "counts":
            counts = tuple(map(int, match.groups()))
            if counts != (results, 0, 0):
                errors.append(f"{suite}: {results} results, but {text!r}")
        elif kind == "verdict":
            if text != "OK":
                errors.append(f"{suite}: the suite ended with {text}")
        elif kind == "END":
            ends["END"] = (when, int(match[3]) / 1000)
            if int(match[1]) != len(suites):
                errors.append(f"END has {match[1]} suites, not {len(suites)}")
            if int(match[2]) != 0:
                errors.append(f"END has {match[2]} failures")

    if found != list(suites):
        missing = [name for name in suites if name not in found]
        errors.append(f"the suites are not the expected ones, missing: {missing}")
    if "END" not in ends:
        errors.append(f"no END line; the last case was {case} of {suite}")
    elif check_clock and "SUITE" in ends:
        pc, board = (end - start for start, end in zip(ends["SUITE"], ends["END"]))
        if abs(pc - board) > CLOCK_TOLERANCE * pc:
            errors.append(f"the run took {pc:.2f} s, but {board:.2f} s on the board")
    return errors


def receive(chunks, show, start, start_limit, end, end_limit, after_end=0):
    """The lines from the first that matches start, as judge() takes them.

    chunks yields the time and the bytes that came, which may be none. The
    reading ends with chunks, at a limit, or after_end seconds after a line that
    matches end. show gets every line, those before start too, whose number of
    bytes is the second value returned.
    """
    lines = []
    skipped = 0
    rest = b""
    ended = False
    deadline = None

    def take(when, raw):
        nonlocal skipped, deadline, ended
        text = raw.decode("ascii", "backslashreplace").rstrip("\r\n")
        show(text)
        if not lines and not start.fullmatch(text):
            skipped += len(raw)
            return
        if not lines:
            deadline = when + end_limit
        lines.append((when, text if raw.endswith(b"\n") else text + " (cut off)"))
        if not ended and end and end.fullmatch(text):
            ended = True
            deadline = when + after_end

    for when, data in chunks:
        if deadline is None:
            deadline = when + start_limit
        if when > deadline:
            break
        *complete, rest = (rest + data).split(b"\n")
        for raw in complete:
            take(when, raw + b"\n")
    if rest:
        take(when, rest)
    return lines, skipped


def port_chunks(port):
    import serial  # Only here, so that the rest runs without pyserial.

    with serial.Serial(port, BAUD, timeout=0.1) as stream:
        while True:
            data = stream.read(stream.in_waiting or 1)
            yield time.monotonic(), data


def command_chunks(command, limit, errors):
    """The output of a command, which has to end with status 0 within limit s."""
    process = subprocess.Popen(
        command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE
    )
    chunks = queue.Queue()

    def pump():
        while data := process.stdout.read1():
            chunks.put(data)
        chunks.put(None)

    threading.Thread(target=pump, daemon=True).start()
    deadline = time.monotonic() + limit
    try:
        while data := chunks.get(timeout=max(0, deadline - time.monotonic())):
            yield time.monotonic(), data
            if time.monotonic() > deadline:  # get() does not wait if there is data.
                raise queue.Empty
        status = process.wait(timeout=max(0, deadline - time.monotonic()))
        if status != 0:
            errors.append(f"the command ended with status {status}")
    except (queue.Empty, subprocess.TimeoutExpired):
        errors.append(f"the command was stopped after {limit:g} s")
    finally:
        process.kill()


@contextlib.contextmanager
def shown(path):
    """A function that prints a line and saves it in path, if there is one."""
    if path is None:
        yield print
        return
    with open(path, "a", encoding="utf-8", newline="\n") as log:

        def show(text):
            now = datetime.now().isoformat(" ", "milliseconds")
            print(text, flush=True)
            print(f"[{now}] {text}", file=log, flush=True)

        yield show
    print(f"saved {path}")


def report(lines, skipped, errors):
    print(f"skipped {skipped} bytes before the first line")
    for error in errors:
        print(f"error: {error}")
    if errors:
        print("REGRESSION FAILED")
        return 1
    cases = sum(text.startswith("RUN ") for _, text in lines)
    suites = sum(text.startswith("SUITE ") for _, text in lines)
    print(f"REGRESSION PASSED: {suites} suites, {cases} cases")
    return 0


def main(argv, chunks=None):
    if argv == ["--self-test"]:
        return self_test()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("port", nargs="?", help="serial port, such as COM5")
    parser.add_argument("--record", type=float, metavar="S")
    parser.add_argument("--log", help="file to save the log in")
    parser.add_argument("--limit", type=float, default=COMMAND_LIMIT_S, metavar="S")
    parser.add_argument("--run", nargs=argparse.REMAINDER, metavar="COMMAND")
    args = parser.parse_args(argv)
    if bool(args.port) == bool(args.run):
        parser.error("give either a port or --run with a command")

    errors = []
    log = args.log
    if args.run:
        chunks = command_chunks(args.run, args.limit, errors)
        start_limit = end_limit = after_end = math.inf
    else:
        chunks = chunks or port_chunks(args.port)
        start_limit, end_limit, after_end = START_LIMIT_S, END_LIMIT_S, AFTER_END_S
        log = log or f"regression-{datetime.now():%Y%m%d-%H%M%S}.log"

    with shown(log) as show, contextlib.closing(chunks):
        if args.record is not None:
            lines, _ = receive(
                chunks, show, TASKS_START, start_limit, None, args.record
            )
            print(f"recorded {len(lines)} lines, not judged")
            return 0 if lines else 1
        lines, skipped = receive(
            chunks, show, BEGIN, start_limit, LINES["END"], end_limit, after_end
        )
    suites = EMULATOR_SUITES if args.run else BOARD_SUITES
    if args.run:
        print("the time is not compared with the clock of the PC")
    errors += judge(lines, suites, check_clock=not args.run)
    return report(lines, skipped, errors)


def sample(suites, count=None):
    """The lines of a good log; line i has i * 10 ms on the clock of the board."""
    count = count or len(suites)
    lines = [f"BEGIN suites={count}"]
    for suite in suites:
        lines.append(f"SUITE {suite} ms={len(lines) * 10}")
        for case in ("first_case", "second_case"):
            lines += [f"RUN {case}", f"{suite}:278:{case}:PASS"]
        lines += ["", "-" * 23, "2 Tests 0 Failures 0 Ignored ", "OK"]
    lines.append(f"END suites={count} failures=0 ms={len(lines) * 10}")
    return lines


def self_test():
    def chunks_of(lines, start=0.0, step=0.01):
        yield 0.0, b""
        for i, line in enumerate(lines):
            yield start + i * step, f"{line}\r\n".encode("latin-1")
        yield start + len(lines) * step + 1000, b""

    good = sample(BOARD_SUITES)
    end = good[-1]

    def edited(old, *new):
        """good with the first line that is old replaced by the lines new."""
        i = good.index(old)
        return [*good[:i], *new, *good[i + 1 :]]

    without_mutex = [name for name in BOARD_SUITES if name != "mutex"]
    cyclic_twice = ["cyclic" if n == "alarm" else n for n in BOARD_SUITES]
    swapped = [*BOARD_SUITES[:-2], "ptimer", "xh3irq"]
    suite = "SUITE system-time ms=10"
    run = "RUN first_case"
    passed = "system-time:278:first_case:PASS"
    counts = "2 Tests 0 Failures 0 Ignored "
    empty = "0 Tests 0 Failures 0 Ignored "
    end_ms = (len(good) - 1) * 10
    rejected = [
        (sample(without_mutex, len(BOARD_SUITES)), "missing: ['mutex']"),
        (sample(cyclic_twice), "missing: ['alarm']"),
        (sample(swapped), "not the expected ones"),
        ([*good[1:]], "no END line"),
        ([*good[:-1]], "no END line; the last case was second_case of ptimer"),
        (edited(suite, good[0], suite), "BEGIN after BEGIN"),
        ([*good, end], "END after END"),
        ([*good, "x"], "is unknown: 'x'"),
        ([*good, ""], "blank after END"),
        (edited(run, "x", run), "is unknown: 'x'"),
        (edited(run, run, run), "RUN after RUN"),
        (edited(run), "result after SUITE"),
        (edited(passed, passed, passed), "result after result"),
        (edited(suite, suite, "", "-", empty, "OK"), "blank after SUITE"),
        (edited("OK"), "SUITE after counts"),
        (edited(passed, "usec:278:first_case:PASS"), "usec in system-time"),
        (edited(passed, "system-time:278:x:PASS"), "of x, not first_case"),
        (edited(passed, "system-time:278:first_case:FAIL: why"), ":FAIL: why"),
        (edited(passed, "system-time:278:first_case:IGNORE"), ":IGNORE"),
        (edited(counts, "3 Tests 0 Failures 0 Ignored "), "2 results, but '3 Tests"),
        (edited(counts, "2 Tests 1 Failures 0 Ignored "), "1 Failures"),
        (edited(counts, "2 Tests 0 Failures 1 Ignored "), "1 Ignored"),
        (edited("OK", "FAIL"), "the suite ended with FAIL"),
        (edited(good[0], "BEGIN suites=22"), "BEGIN has 22 suites"),
        (edited(end, end.replace("=24", "=22")), "END has 22 suites"),
        (edited(end, end.replace("failures=0", "failures=1")), "END has 1 failures"),
        (edited(end, end.replace(f"={end_ms}", f"={end_ms * 0.98:.0f}")), "2.12 s"),
        (edited(end, end.replace(f"={end_ms}", f"={end_ms * 1.02:.0f}")), "2.20 s"),
    ]

    with tempfile.TemporaryDirectory() as tmp:
        log = Path(tmp) / "saved.log"

        def expect(status, text, *args, chunks=None):
            log.unlink(missing_ok=True)
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                got = main(["--log", str(log), *args], chunks)
            last_lines = "\n".join(out.getvalue().splitlines()[-8:])
            assert got == status and text in out.getvalue(), (text, got, last_lines)

        passes = "REGRESSION PASSED: 24 suites, 48 cases"
        expect(0, passes, "COM1", chunks=chunks_of(good))
        saved = log.read_text(encoding="utf-8").splitlines()
        assert len(saved) == len(good)
        assert re.fullmatch(r"\[[-0-9]+ [:0-9]+\.\d{3}\] BEGIN suites=24", saved[0])
        for lines, text in rejected:
            expect(1, text, "COM1", chunks=chunks_of(lines))
        # Noise, and the end of another run, before the first line.
        noise = ["\x00\xff\xfe", "OK", end, ""]
        size = sum(len(line) + 2 for line in noise)
        skipped = f"skipped {size} bytes before the first line\n{passes}"
        expect(0, skipped, "COM1", chunks=chunks_of([*noise, *good]))
        near = end.replace(f"={end_ms}", f"={end_ms * 1.005:.0f}")
        expect(0, passes, "COM1", chunks=chunks_of(edited(end, near)))

        def with_a_rest():
            """Output after END that has no line end."""
            for when, data in chunks_of(good):
                yield when, data
                if data.startswith(b"END"):
                    yield when + 1, b"x"

        expect(1, "'x (cut off)'", "COM1", chunks=with_a_rest())
        expect(0, passes, "COM1", chunks=chunks_of(good, start=119))
        expect(1, "no END line", "COM1", chunks=chunks_of(good, start=121))
        # The board is as slow as the PC sees it: 109 s and 131 s for the run.
        for step, status, text in ((0.5, 0, passes), (0.6, 1, "no END line")):
            slower = {f"ms={i * 10}": f"ms={i * step * 1000:.0f}" for i in range(999)}
            slow = [
                re.sub(r"ms=\d+", lambda ms: slower[ms[0]], line) for line in good
            ]
            expect(status, text, "COM1", chunks=chunks_of(slow, step=step))

        # --run takes the shorter list and the status of the command.
        text_file = Path(tmp) / "output.txt"
        print_text = "import sys; sys.stdout.write(open(sys.argv[1]).read() + '\\n')"
        text_file.write_text("\n".join(sample(EMULATOR_SUITES)))
        command = [sys.executable, "-c", print_text, str(text_file)]
        expect(0, "PASSED: 22 suites, 44 cases", "--run", *command)
        command[2] += "; sys.exit(3)"
        expect(1, "the command ended with status 3", "--run", *command)
        text_file.write_text("\n".join(sample(EMULATOR_SUITES)[:-1]))
        command[2] = print_text + "; sys.stdout.flush(); import time; time.sleep(60)"
        stopped = (
            "the command was stopped after 5 s\n"
            "error: no END line; the last case was second_case of wait-context\n"
        )
        expect(1, stopped, "--limit", "5", "--run", *command)
        # The limit also stops a command that does not pause, and one that lives
        # on after it has closed its output.
        endless = (
            "import time; end = time.monotonic() + 5\n"
            "while time.monotonic() < end: print('x', flush=True)"
        )
        silent = "import os, time; os.close(1); time.sleep(60)"
        for program in (endless, silent):
            command[2] = program
            expect(1, "was stopped after 1 s", "--limit", "1", "--run", *command)
        text_file.write_text("\n".join(good))
        command[2] = print_text
        expect(1, "BEGIN has 24 suites, not 22", "--run", *command)

        # --record counts its time from the first line of the program.
        record = ("COM1", "--record", "10")
        # The board can send a NUL right before that line, when its UART starts.
        lines = ["x", "\0tsukumo pico2w tasks", *(f"seq={i}" for i in range(1, 21))]
        late = chunks_of(lines, start=118, step=1)
        expect(0, "recorded 11 lines", *record, chunks=late)
        assert "seq=10" in log.read_text() and "seq=11" not in log.read_text()
        too_late = chunks_of(lines, start=120, step=1)
        expect(1, "recorded 0 lines", *record, chunks=too_late)
        expect(1, "recorded 0 lines", *record, chunks=chunks_of(["x"]))
    print("run_regression self-test passed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
