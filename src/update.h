/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Self-update (brickio's appupdate): Conduit's release, its package (one build for the Brick, Brick Hammer and Brick
 * Pro), and the files that are the player's. main.c reads the status and drives it. */
#pragma once
#include "appupdate.h"

/* the version: the default for plain builds; releases are built with VERSION=<tag> (see the Makefile) */
#ifndef CONDUIT_VERSION
#define CONDUIT_VERSION "1.7.1"
#endif

extern const UpdateApp conduit_release;
