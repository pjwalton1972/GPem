#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# The film for video.gpe: a moving pattern, with B-frames that share a packet with others
ffmpeg -v error -y -f lavfi -i "testsrc2=s=160x128:r=25:d=2" -c:v libxvid -bf 2 -b:v 150k -g 25 -bitexact "$(dirname "$0")/video.avi"
