#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Small Linux user-space probes. No implicit writes on startup."""
import argparse
import errno
import os
import struct
import time


def decode(data):
    if len(data) != 6:
        raise ValueError(f"expected 6 bytes, got {len(data)}")
    return struct.unpack("<HHH", data)


def check_led(command):
    if command not in ("0", "1"):
        raise ValueError("LED accepts only 0 or 1")
    return bytes([int(command)])


def read_key(data):
    if len(data) != 4:
        raise ValueError("short key event")
    event, = struct.unpack("<i", data)
    if event not in (0, 2):
        raise ValueError(f"unexpected event {event}")
    return "press" if not event else "idle"


def exclusive(path):
    first = os.open(path, os.O_WRONLY)
    try:
        try:
            second = os.open(path, os.O_WRONLY)
        except OSError as exc:
            if exc.errno != errno.EBUSY:
                raise
        else:
            os.close(second)
            raise RuntimeError("second open succeeded, check exclusive=1")
    finally:
        os.close(first)
    os.close(os.open(path, os.O_WRONLY))
    print("second open: EBUSY; reopen after close: OK")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("device", choices=["chrdevbase", "newchrled", "gpioled", "key", "ap3216c", "exclusive"])
    parser.add_argument("value", nargs="?", choices=["0", "1"])
    parser.add_argument("--samples", type=int, default=10)
    args = parser.parse_args()
    name = args.device
    write = name in ("newchrled", "gpioled")
    if write != (args.value is not None) or args.samples < 1:
        parser.error("supply 0/1 only for LED devices; --samples must be positive")
    if name == "exclusive":
        exclusive("/dev/gpioled")
        return
    path = "/dev/" + name
    fd = os.open(path, os.O_WRONLY if write else os.O_RDONLY)
    try:
        if write:
            if os.write(fd, check_led(args.value)) != 1:
                raise OSError("short LED write")
        elif name == "chrdevbase":
            print(os.read(fd, 100).decode().strip())
            if os.read(fd, 1):
                raise RuntimeError("expected EOF")
        else:
            for _ in range(args.samples):
                if name == "key":
                    print(read_key(os.read(fd, 4)), flush=True)
                    time.sleep(0.05)
                else:
                    print("IR=%d ALS=%d PS=%d" % decode(os.read(fd, 6)), flush=True)
                    time.sleep(0.25)
    finally:
        os.close(fd)


if __name__ == "__main__":
    main()
