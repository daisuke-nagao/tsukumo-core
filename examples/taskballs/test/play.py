# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

"""Plays TASKBALLS on QEMU and checks the screen and the scheduling effect.

Usage: play.py <qemu-system-riscv32> <taskballs.elf> <work dir>

The test is the user's flow: boot, look at the display (QMP screendump), press
H, watch the move rates the program prints, press H again and quit with Q; then
boot once more without the ramfb device. It runs on the host clock because the
rates are real-time rates. The serial port is a TCP port on 127.0.0.1; QMP is on
QEMU's stdin and stdout.
"""

import json
import os
import queue
import re
import socket
import subprocess
import sys
import threading
import time
from collections import Counter

WIDTH, HEIGHT = 640, 480
BALLS = [  # name, (R, G, B), above the hog in priority
    ("red", (0xFF, 0x40, 0x40), True),
    ("orange", (0xFF, 0xA0, 0x30), True),
    ("yellow", (0xFF, 0xE0, 0x40), True),
    ("green", (0x40, 0xFF, 0x60), False),
    ("cyan", (0x40, 0xC0, 0xFF), False),
    ("violet", (0xC0, 0x60, 0xFF), False),
]
MIN_PIXELS = 50
# A disc stays in full color only until the next fade, 100 ms later: a ball
# covers well under 1000 pixels in that time. Without the fade its trail would
# stay in full color and grow past this within seconds.
MAX_PIXELS = 2000
ABOVE_MIN = 0.60  # Balls above the hog keep at least this part of their rate.
BELOW_MAX = 0.50  # Balls below the hog fall to at most this part.
BELOW_MIN = 0.10  # But they still move: the hog leaves 40 ms of every 200.
RECOVER_MIN = 0.80  # After the second H every ball is back near its rate.
RATE_LINES = 3  # Rate lines averaged for a table (each is one second).


class Failure(Exception):
    pass


class Serial:
    """Line reader over a socket. Every read has a deadline."""

    def __init__(self, sock):
        self.sock = sock
        self.buf = b""
        self.transcript = []

    def read_line(self, deadline):
        while b"\n" not in self.buf:
            left = deadline - time.monotonic()
            if left <= 0:
                raise Failure("timed out waiting for a line from the serial port")
            self.sock.settimeout(left)
            try:
                chunk = self.sock.recv(4096)
            except socket.timeout:
                raise Failure("timed out waiting for a line from the serial port")
            if not chunk:
                raise Failure("QEMU closed the serial port")
            self.buf += chunk
        line, self.buf = self.buf.split(b"\n", 1)
        text = line.decode("ascii", "replace").strip()
        self.transcript.append(text)
        return text

    def expect(self, prefix, timeout):
        deadline = time.monotonic() + timeout
        try:
            while True:
                if self.read_line(deadline).startswith(prefix):
                    return
        except Failure as e:
            raise Failure(f"never saw {prefix!r}: {e}")

    def send(self, data):
        self.sock.sendall(data)

    def rates(self, skip, keep, timeout=10):
        """Mean rate of each ball over `keep` RATE lines after `skip` lines."""
        deadline = time.monotonic() + timeout
        rows = []
        seen = 0
        while len(rows) < keep:
            line = self.read_line(deadline)
            m = re.fullmatch(r"RATE((?: \d+){6}) HOG ([01])", line)
            if not m:
                continue
            seen += 1
            if seen > skip:
                rows.append(([int(v) for v in m.group(1).split()], int(m.group(2))))
        return rows


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def connect(port, what, timeout=10):
    deadline = time.monotonic() + timeout
    while True:
        try:
            return socket.create_connection(("127.0.0.1", port), timeout=1)
        except OSError:
            if time.monotonic() > deadline:
                raise Failure(f"cannot connect to the {what} port of QEMU")
            time.sleep(0.1)


class Qmp:
    """QMP over QEMU's stdin and stdout (-qmp stdio).

    Not a TCP port: QMP gives full control of the VM and of files the user can
    write, and any local process could connect to a port before the test does.
    A thread reads the replies, because a pipe has no read timeout on Windows.
    """

    def __init__(self, proc):
        self.proc = proc
        self.lines = queue.Queue()
        threading.Thread(target=self._pump, daemon=True).start()
        self.read()  # Greeting.
        self.command("qmp_capabilities")

    def _pump(self):
        for line in self.proc.stdout:
            self.lines.put(line)
        self.lines.put(None)

    def read(self, timeout=10):
        try:
            line = self.lines.get(timeout=timeout)
        except queue.Empty:
            raise Failure("timed out waiting for QMP")
        if line is None:
            raise Failure("QEMU closed its QMP output")
        return json.loads(line)

    def command(self, name, **arguments):
        msg = {"execute": name}
        if arguments:
            msg["arguments"] = arguments
        self.proc.stdin.write(json.dumps(msg).encode() + b"\r\n")
        self.proc.stdin.flush()
        while True:
            reply = self.read()
            if "return" in reply:
                return reply["return"]
            if "error" in reply:
                raise Failure(f"QMP {name} failed: {reply['error']}")
            # Anything else is an event.


def parse_ppm(data):
    m = re.match(rb"P6\s+(?:#[^\n]*\n\s*)*(\d+)\s+(\d+)\s+(\d+)\s", data)
    if not m or int(m.group(3)) != 255:
        raise Failure("the screendump is not a P6 PPM with 8-bit channels")
    w, h = int(m.group(1)), int(m.group(2))
    pixels = data[m.end():]
    if len(pixels) != w * h * 3:
        raise Failure(f"the screendump holds {len(pixels)} bytes, not {w}x{h}x3")
    return w, h, pixels


def check_screen(qmp, path):
    """Takes screendumps until one shows every ball in its full color.

    A fade every 100 ms darkens a disc until its ball moves again, so a single
    dump can catch a ball dimmed.
    """
    problem = "no screendump taken"
    for _ in range(20):
        qmp.command("screendump", filename=path.replace("\\", "/"))
        with open(path, "rb") as f:
            w, h, pixels = parse_ppm(f.read())
        if (w, h) != (WIDTH, HEIGHT):
            raise Failure(f"the screen is {w}x{h}, not {WIDTH}x{HEIGHT}")
        count = Counter(zip(pixels[0::3], pixels[1::3], pixels[2::3]))
        wrong = [
            f"{name} {count[rgb]}"
            for name, rgb, _ in BALLS
            if not MIN_PIXELS <= count[rgb] <= MAX_PIXELS
        ]
        if not wrong:
            return
        problem = "pixels of full color not in %d..%d: %s" % (
            MIN_PIXELS,
            MAX_PIXELS,
            ", ".join(wrong),
        )
        time.sleep(0.13)
    raise Failure(problem)


def mean_rates(rows):
    return [sum(r[0][i] for r in rows) / len(rows) for i in range(len(BALLS))]


def print_table(title, rates, base=None):
    print(title)
    for (name, _, _), r in zip(BALLS, rates):
        extra = "" if base is None else f"  ({r / base[name]:.0%} of baseline)"
        print(f"  {name:7s} {r:6.1f} moves/s{extra}")


def play(qemu, elf, work):
    p_serial = free_port()
    errlog = open(os.path.join(work, "qemu-stderr.txt"), "wb")
    proc = subprocess.Popen(
        [
            qemu,
            "-machine", "virt", "-bios", "none", "-device", "ramfb",
            "-display", "none",
            "-serial", f"tcp:127.0.0.1:{p_serial},server=on,wait=on",
            "-qmp", "stdio",
            "-kernel", elf,
        ],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=errlog,
    )  # fmt: skip
    serial = None
    try:
        serial = Serial(connect(p_serial, "serial"))
        qmp = Qmp(proc)

        serial.expect("RAMFB OK 640x480", 10)
        for i in range(len(BALLS)):
            serial.expect(f"BALL {i + 1} {BALLS[i][0]} ", 5)

        base_rows = serial.rates(skip=1, keep=RATE_LINES)
        base = mean_rates(base_rows)
        if any(r <= 0 for r in base):
            raise Failure(f"a ball did not move without the hog: {base}")
        by_name = {name: r for (name, _, _), r in zip(BALLS, base)}
        print_table("baseline (hog off)", base)

        check_screen(qmp, os.path.join(work, "screen.ppm"))

        serial.send(b"h")
        serial.expect("HOG ON", 5)
        hog_rows = serial.rates(skip=1, keep=RATE_LINES)
        if any(r[1] != 1 for r in hog_rows):
            raise Failure(f"RATE lines do not say HOG 1: {hog_rows}")
        hog = mean_rates(hog_rows)
        print_table("hog on", hog, by_name)
        bad = []
        for (name, _, above), r in zip(BALLS, hog):
            ratio = r / by_name[name]
            if above and ratio < ABOVE_MIN:
                bad.append(f"{name} (above the hog) kept {ratio:.0%}, need >= {ABOVE_MIN:.0%}")
            if not above and not BELOW_MIN <= ratio <= BELOW_MAX:
                bad.append(
                    f"{name} (below the hog) kept {ratio:.0%}, "
                    f"need {BELOW_MIN:.0%}..{BELOW_MAX:.0%}"
                )
        if bad:
            raise Failure("the hog did not show its effect: " + "; ".join(bad))

        serial.send(b"h")
        serial.expect("HOG OFF", 5)
        off_rows = serial.rates(skip=1, keep=RATE_LINES)
        if any(r[1] != 0 for r in off_rows):
            raise Failure(f"RATE lines do not say HOG 0: {off_rows}")
        off = mean_rates(off_rows)
        print_table("hog off again", off, by_name)
        slow = [
            f"{name} back to {r / by_name[name]:.0%}"
            for (name, _, _), r in zip(BALLS, off)
            if r / by_name[name] < RECOVER_MIN
        ]
        if slow:
            raise Failure(
                f"the hog did not stop (need >= {RECOVER_MIN:.0%}): " + ", ".join(slow)
            )
        serial.send(b"q")
        serial.expect("BYE", 5)
        try:
            status = proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            raise Failure("QEMU did not exit within 10 s of BYE")
        if status != 0:
            raise Failure(f"QEMU exited with status {status}")
        return serial
    except Failure as e:
        lines = serial.transcript if serial else []
        print(f"FAILED: {e}\n--- serial transcript ---")
        print("\n".join(lines))
        print(f"--- see also {os.path.join(work, 'qemu-stderr.txt')} ---")
        return None
    finally:
        if proc.poll() is None:
            proc.kill()
        proc.wait()
        errlog.close()


def no_ramfb(qemu, elf):
    """Without -device ramfb the program must say so and stop."""
    proc = subprocess.Popen(
        [
            qemu,
            "-machine", "virt", "-bios", "none", "-display", "none",
            "-monitor", "none", "-serial", "stdio",
            "-kernel", elf,
        ],
        stdin=subprocess.PIPE,  # Not NUL: QEMU's stdio reader would spin on it.
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
    )  # fmt: skip
    lines = queue.Queue()

    def pump():
        for line in proc.stdout:
            lines.put(line.decode("ascii", "replace").strip())

    threading.Thread(target=pump, daemon=True).start()
    seen = []
    deadline = time.monotonic() + 10
    try:
        while time.monotonic() < deadline:
            try:
                line = lines.get(timeout=max(0.0, deadline - time.monotonic()))
            except queue.Empty:
                seen.append("(no more output within 10 s)")
                break
            seen.append(line)
            if line == "RAMFB ERROR -42":
                break
        if "RAMFB ERROR -42" not in seen:
            print("FAILED: no 'RAMFB ERROR -42' without -device ramfb, output was:")
            print("\n".join(seen))
            return False
        # Stopping is part of the contract: a program that went on would print
        # RAMFB OK and the BALL lines right away.
        try:
            extra = lines.get(timeout=1)
        except queue.Empty:
            return True
        print(f"FAILED: the program went on after RAMFB ERROR: {extra!r}")
        return False
    finally:
        proc.kill()
        proc.wait()


def main():
    if len(sys.argv) != 4:
        sys.exit(f"usage: {sys.argv[0]} <qemu> <taskballs.elf> <work dir>")
    qemu, elf, work = sys.argv[1:]
    os.makedirs(work, exist_ok=True)
    if play(qemu, os.path.abspath(elf), os.path.abspath(work)) is None:
        sys.exit(1)
    if not no_ramfb(qemu, os.path.abspath(elf)):
        sys.exit(1)
    print("PASSED")


if __name__ == "__main__":
    main()
