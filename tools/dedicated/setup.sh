#!/bin/sh
# OpenTM2 dedicated servers on a Linux machine (Debian or Ubuntu 22.04 and later, x86-64), kept running by systemd:
#
#   sudo sh setup.sh "/path/to/Twisted Metal 2 (USA).cue" [HOW MANY] [NAME] [APPIMAGE]
#
# The disc's .cue and its .bin files are copied to /var/lib/opentm2/disc. Each server is a folder of its own there (1, 2, ...)
# with its settings (data/OpenTM2/dedicated.ini, made once and then yours to change) and its own copy of the game, which it
# updates itself when nobody is on it. Run again: more servers, or a game replaced; settings are kept. Its UDP ports are
# 27531 and up: open them in the machine's firewall.
set -eu
cue=${1:?the PlayStation disc: its .cue file}; n=${2:-1}; name=${3:-OpenTM2 Dedicated}; image=${4:-}
[ "$(id -u)" = 0 ] || { echo "Run it as root (sudo)."; exit 1; }
[ "$(uname -m)" = x86_64 ] || { echo "x86-64 only."; exit 1; }
[ -f "$cue" ] || { echo "No file: $cue"; exit 1; }
home=/var/lib/opentm2
id opentm2 >/dev/null 2>&1 || useradd --system --home-dir $home --shell /usr/sbin/nologin opentm2
mkdir -p $home/disc
from=$(cd "$(dirname "$cue")" && pwd)
if [ "$from" != "$home/disc" ]; then
    cp "$cue" $home/disc/
    # (the .bin files the .cue names)
    sed -n 's/^[[:space:]]*FILE[[:space:]]*"\(.*\)".*/\1/p' "$cue" | tr -d '\r' | while IFS= read -r f; do cp "$from/$f" $home/disc/; done
fi
disc="$home/disc/$(basename "$cue")"
command -v curl >/dev/null || { apt-get update && apt-get install -y curl; }
if [ -z "$image" ]; then
    image=$(mktemp)
    curl -fL -o "$image" https://github.com/Tokatta007/OpenTM2/releases/latest/download/OpenTM2-Linux-x86_64.AppImage
fi
cat > $home/run.sh <<R
#!/bin/sh
exec $home/\$1/OpenTM2.AppImage --dedicated "--game=$disc"
R
cat > /etc/systemd/system/opentm2@.service <<'U'
[Unit]
Description=OpenTM2 dedicated server %i
After=network-online.target
Wants=network-online.target
StartLimitIntervalSec=0

[Service]
User=opentm2
WorkingDirectory=/var/lib/opentm2/%i
# its settings, profile and log's folder; the AppImage unpacks itself (no FUSE on a server)
Environment=XDG_DATA_HOME=/var/lib/opentm2/%i/data APPIMAGE_EXTRACT_AND_RUN=1
ExecStart=/bin/sh /var/lib/opentm2/run.sh %i
Restart=always
RestartSec=10
TimeoutStopSec=20
Nice=-5
MemoryMax=1G
NoNewPrivileges=yes
PrivateTmp=yes
PrivateDevices=yes
ProtectHome=yes
ProtectSystem=strict
ReadWritePaths=/var/lib/opentm2

[Install]
WantedBy=multi-user.target
U
systemctl daemon-reload
i=1
while [ "$i" -le "$n" ]; do
    d=$home/$i; port=$((27530 + i))
    mkdir -p "$d/data/OpenTM2"
    systemctl stop "opentm2@$i" 2>/dev/null || true
    cp "$image" "$d/OpenTM2.AppImage.tmp" && chmod 755 "$d/OpenTM2.AppImage.tmp" && mv "$d/OpenTM2.AppImage.tmp" "$d/OpenTM2.AppImage"
    [ -f "$d/data/OpenTM2/dedicated.ini" ] || printf 'name = %s %d\nmax_players = 16\nlan = 0\npool = 1\nport = %d\n' "$name" "$i" "$port" > "$d/data/OpenTM2/dedicated.ini"
    i=$((i + 1))
done
chown -R opentm2:opentm2 $home
command -v ufw >/dev/null && ufw status | grep -q '^Status: active' && ufw allow 27531:$((27530 + n))/udp
i=1
while [ "$i" -le "$n" ]; do systemctl enable --now "opentm2@$i"; i=$((i + 1)); done
echo
echo "$n server(s) running. The first start takes a minute (menu pictures from the disc). Its log:  journalctl -fu opentm2@1"
