/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "update.h"

#include <string.h>

/* the settings, the audio choices and the routing, the logs and reports, the takes and sessions */
static int mine(const char *rel, int exists)
{
    (void)exists;
    return !strcmp(rel, "conduit.cfg") || !strcmp(rel, "audio.txt") || !strcmp(rel, "routing.txt") ||
           !strcmp(rel, "log.txt") || !strcmp(rel, "log.1.txt") || !strcmp(rel, "log.2.txt") ||
           !strcmp(rel, "sysinfo.txt") || !strcmp(rel, "conduit_diag.txt") || !strncmp(rel, "recordings/", 11);
}

const UpdateApp conduit_release = {
    .repo = "sydilaxe/Trimui-Conduit-dev",
    .version = CONDUIT_VERSION,
    .asset = "Conduit-mustardos.muxapp",
    .folder = "Conduit/",
    .binary = "conduit",
    .api_env = "CONDUIT_UPDATE_API",
    .mine = mine,
};
