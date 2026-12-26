#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Needs cc65.
set -e
cd "$(dirname "$0")"
for t in supervision:sv gamate:gam; do
  n=${t%:*}
  ca65 $n.s -o /tmp/$n.o && ld65 -C $n.cfg /tmp/$n.o -o $n.${t#*:}
done
