#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Read-only, no automatic upload, no I2C scans or writes.
set -eu
date -u
uname -r
uname -m
if test -f /etc/nv_tegra_release; then head -1 /etc/nv_tegra_release; fi
for mod in chrdevbase newchrled gpioled keyirq ap3216c; do
    if test -d "/sys/module/$mod"; then echo "$mod loaded"; fi
done
for n in chrdevbase newchrled gpioled key ap3216c; do
    if test -c "/dev/$n"; then stat -c '%n major:minor (hex) %t:%T' "/dev/$n"; fi
done
for dev in /sys/bus/i2c/devices/*-001e; do
    if test -L "$dev/driver"; then echo "$dev -> $(readlink "$dev/driver")"; fi
done
grep -F Key0_IRQ /proc/interrupts || :
