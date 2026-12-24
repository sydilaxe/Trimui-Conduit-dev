/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host updater: does what the app does when you press A on the update prompt,
 * from the command line, for tests (lib/brickio/tools/fake_github.py) and for trying a
 * release before it reaches the TrimUI.
 *
 * usage: conduit_update APP_DIR [--force]
 *   checks GitHub (or CONDUIT_UPDATE_API) for a release newer than CONDUIT_VERSION and
 *   installs it into APP_DIR, which needs cacert.pem for HTTPS */
#include "update.h"

int main(int argc, char **argv)
{
    update_setup(&conduit_release);
    return update_main(argc, argv);
}
