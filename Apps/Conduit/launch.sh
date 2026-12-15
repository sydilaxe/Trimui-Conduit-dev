#!/bin/sh
# Conduit launcher for the TrimUI Brick, Brick Hammer and Brick Pro: under MustardOS run through
# mux_launch.sh; under NextUI it is the pak's launch.sh (Tools/tg5040/Conduit.pak), run by NextUI itself.
# All four cores stay online, at full speed, while it runs.
cd "$(dirname "$0")"

CPU=/sys/devices/system/cpu
gov_was=$(cat $CPU/cpu0/cpufreq/scaling_governor 2>/dev/null)
for c in 0 1 2 3; do
    [ -f $CPU/cpu$c/online ] && echo 1 > $CPU/cpu$c/online 2>/dev/null
done
echo performance > $CPU/cpu0/cpufreq/scaling_governor 2>/dev/null

export LD_LIBRARY_PATH="/usr/lib:$LD_LIBRARY_PATH"
export HOME="$(pwd)"
export CONDUIT_REC_DIR="${CONDUIT_REC_DIR:-$(pwd)/recordings}"
export CONDUIT_CFG="$(pwd)/conduit.cfg"
# use the firmware's controller mappings when it has them
[ -f /usr/lib/gamecontrollerdb.txt ] && export SDL_GAMECONTROLLERCONFIG_FILE=/usr/lib/gamecontrollerdb.txt

# Optional: CONDUIT_UPDATE=0 ./conduit  never checks GitHub for a new version (an update replaces this
# file: set it again after)
# Troubleshooting (an update replaces this file: set them again after):
#   CONDUIT_LOG=2       log.txt gets a status line every second, and every button press (1: every
#                       10 s, the default; 0: off, but a crash is still logged)
#   CONDUIT_BUFFER=1024 frames a sound buffer (IO > Buffer sets it too; Auto by default): bigger rides
#                       out dropouts, which log.txt's HINT lines point out
#   Audio mode and the newer USB audio driver are on by default (log.txt: "audio mode:", "driver:",
#   and LATENCY / ISSUE / SUMMARY lines for the latency and any dropouts):
#   CONDUIT_TUNE=0      no audio mode (full CPU speed, other interrupts off the audio cores, Wi-Fi off once
#                       the update check is done; all put back on exit). CONDUIT_WIFI=1: Wi-Fi left on
#   CONDUIT_DRIVER=builtin  the Brick's own 4.9 USB audio driver, not Linux 5.15's (snd-usb-audio-bk.ko). A
#                       run with the newer one that doesn't end cleanly writes driver-off.txt and turns it
#                       off: delete that file to try it again
#   CONDUIT_AUDIO_PATH=sdl  the old SDL sound path instead of brickio (or audio_path=sdl in conduit.cfg)
#   clock@<vendor:product>=internal|adat  (a line in audio.txt, not here) the clock source of an interface
#                       that has more than one, as the MCHStreamer (clock@2752:0019=adat); the audio pop-up's
#                       CLOCK row sets it, and "CLOCK ... NOT LOCKED" shows when the source has no signal
#   Multichannel (IO > MULTICHANNEL, kept in conduit.cfg): off by default, the mix on 1-2 as in stereo
#   CONDUIT_SYSINFO=0   no sysinfo.txt (the system report, see sysinfo.sh)
# log.txt is this run's; log.1.txt and log.2.txt are the two before, so the log of a run that
# crashed is still there after starting again
[ -f log.1.txt ] && mv -f log.1.txt log.2.txt
[ -f log.txt ] && mv -f log.txt log.1.txt
[ "${CONDUIT_SYSINFO:-1}" != 0 ] && [ "${CONDUIT_LOG:-1}" != 0 ] && ./sysinfo.sh start conduit
# exit status 75: the app has just updated itself, so start the new version (in the same log)
while :; do
    ./conduit >> log.txt 2>&1
    st=$?
    how=""
    [ $st -gt 128 ] && how=" (killed by signal $((st - 128)))"
    echo "== conduit exited with status $st$how at $(date)" >> log.txt
    [ $st -eq 75 ] || break
done
./sysinfo.sh stop conduit
sync

[ -n "$gov_was" ] && echo "$gov_was" > $CPU/cpu0/cpufreq/scaling_governor 2>/dev/null
