# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

"""Boots the lwIP example on QEMU and checks what a user of it sees.

usage: echo.py <qemu-system-riscv32> <lwip.elf>

QEMU runs with user-mode networking: the guest is 10.0.2.15 behind the
gateway 10.0.2.2, and UDP port 7 of the guest is forwarded to a port of the
host. Each case below is one promise of the example. A failed case prints a
line with ":FAIL:", which ctest takes as a failure.
"""

import queue
import socket
import subprocess
import sys
import threading
import time

BOOT_TIMEOUT_S = 20.0
PING_TIMEOUT_S = 10.0
ECHO_TIMEOUT_S = 10.0


def free_udp_port():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class Guest:
    """The QEMU process and the lines that the guest writes to its serial port."""

    def __init__(self, qemu, elf, host_port):
        command = [
            qemu,
            "-machine", "virt",
            "-bios", "none",
            "-nographic",
            # The driver speaks the modern virtio-mmio interface only.
            "-global", "virtio-mmio.force-legacy=false",
            "-netdev", f"user,id=n0,hostfwd=udp:127.0.0.1:{host_port}-:7",
            "-device", "virtio-net-device,netdev=n0",
            "-kernel", elf,
        ]
        self.lines = []
        self._queue = queue.Queue()
        self.process = subprocess.Popen(
            command,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
        )
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        for raw in self.process.stdout:
            self._queue.put(raw.decode("utf-8", "replace").rstrip("\r\n"))
        self._queue.put(None)

    def wait_for(self, text, timeout):
        """Returns True once a line holds text, or False on timeout or exit."""
        for line in self.lines:
            if text in line:
                return True
        deadline = time.monotonic() + timeout
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                return False
            try:
                line = self._queue.get(timeout=remaining)
            except queue.Empty:
                return False
            if line is None:
                return False
            self.lines.append(line)
            if text in line:
                return True

    def stop(self):
        self.process.kill()
        self.process.wait()


def case_boots_and_reports_ready(guest, host_port):
    """The example starts, finds the network device and reports LWIP READY."""
    if not guest.wait_for("LWIP READY", BOOT_TIMEOUT_S):
        return "no LWIP READY within %.0f s" % BOOT_TIMEOUT_S
    return None


def case_pings_the_gateway(guest, host_port):
    """The guest sends a ping to 10.0.2.2 and gets the reply (ARP and ICMP)."""
    if not guest.wait_for("PING OK", PING_TIMEOUT_S):
        return "no PING OK within %.0f s" % PING_TIMEOUT_S
    return None


def case_echoes_udp_datagrams(guest, host_port):
    """A datagram sent to the forwarded port comes back unchanged from UDP port 7.

    UDP gives no notice when the guest is not listening yet, so the datagram is
    sent again every half second until the echo comes.
    """
    payload = b"tsukumo-core lwip echo"
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.settimeout(0.5)
        deadline = time.monotonic() + ECHO_TIMEOUT_S
        while time.monotonic() < deadline:
            s.sendto(payload, ("127.0.0.1", host_port))
            try:
                data, _ = s.recvfrom(2048)
            except socket.timeout:
                continue
            if data != payload:
                return "the echo is %r, not %r" % (data, payload)
            return None
    return "no echo within %.0f s" % ECHO_TIMEOUT_S


CASES = [
    case_boots_and_reports_ready,
    case_pings_the_gateway,
    case_echoes_udp_datagrams,
]


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    qemu, elf = sys.argv[1], sys.argv[2]
    host_port = free_udp_port()
    guest = Guest(qemu, elf, host_port)
    failures = 0
    try:
        for case in CASES:
            reason = case(guest, host_port)
            if reason is None:
                print("PASS", case.__name__)
            else:
                failures += 1
                print(":FAIL:", case.__name__, reason)
    finally:
        guest.stop()
    if failures:
        print("--- serial output of the guest ---")
        print("\n".join(guest.lines))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
