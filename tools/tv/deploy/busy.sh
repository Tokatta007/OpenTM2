#!/bin/bash
# OpenTM2 TV (tv.ini: busy = ...): ends with 0 while somebody is on one of this computer's dedicated servers, in a match or in
# its lobby. Each server logs who is on it at every change, "network: lobby 7: [1] A car .. [2] B car ..", and nothing after the
# number once it is empty: the last such line says it. A log that cannot be read counts as somebody there.
#   SERVERS="1 2 3" busy.sh
shopt -s nocasematch
[ -e "${PRETEND:-/nonexistent}" ] && exit 0 # (tests: that file there is somebody)
for i in ${SERVERS:-1 2 3}; do
    systemctl is-active --quiet "opentm2@$i" || continue
    [ -n "$(journalctl -q -u "opentm2@$i" -n 1 -o cat --no-pager 2>/dev/null)" ] || exit 0
    line=$(journalctl -q -u "opentm2@$i" -g '^network: lobby [0-9]+:' -n 1 -o cat --no-pager 2>/dev/null) # (none: idle for so long that its log is gone)
    [[ $line == *"["* ]] && exit 0
done
exit 1
