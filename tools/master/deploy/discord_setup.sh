#!/bin/sh
# The open servers in a Discord channel (discord_servers.py), as a service beside the master (setup.sh first). Run as
# root in the folder holding these files, on ONE master only (the droplet: two would post two lists):
#   sh discord_setup.sh
# It asks for the channel's webhook URL (Discord: the channel's settings, Integrations, Webhooks, Copy Webhook URL) the
# first time, unseen, and keeps it in /etc/tm2-master/discord_webhook (only root and the service can read it). Run it
# again after copying newer files; "sh discord_setup.sh new" asks for a new URL; "sh discord_setup.sh off" stops it.
set -e
HOOK=/etc/tm2-master/discord_webhook
if [ "$1" = "off" ]; then
    systemctl disable --now tm2-discord 2>/dev/null || true
    echo "The Discord server list is off (the URL kept in $HOOK; delete it to forget it)."
    exit 0
fi
command -v python3 >/dev/null 2>&1 || { apt-get update -y; apt-get install -y python3; }
id tm2master >/dev/null 2>&1 || { echo "Run setup.sh first (the master server)."; exit 1; }
mkdir -p /etc/tm2-master
if [ ! -s "$HOOK" ] || [ "$1" = "new" ]; then
    printf "Paste the Discord webhook URL (it is not shown), then press Enter: "
    stty -echo 2>/dev/null || true
    read -r URL
    stty echo 2>/dev/null || true
    echo
    case "$URL" in
        https://discord.com/api/webhooks/*|https://discordapp.com/api/webhooks/*) ;;
        *) echo "That is not a Discord webhook URL (it starts https://discord.com/api/webhooks/)."; exit 1 ;;
    esac
    case "$URL" in
        *https://*https://*) echo "That holds more than one URL (pasted twice?). Run it again and paste once: nothing shows, that is fine."; exit 1 ;;
    esac
    echo "Got a URL of ${#URL} letters."
    umask 077
    printf "%s\n" "$URL" > "$HOOK"
    URL=
    rm -f /var/lib/tm2-master/discord_message_id # (a new webhook: a new message)
fi
chown root:tm2master "$HOOK"
chmod 640 "$HOOK"
install -m 755 discord_servers.py /usr/local/bin/tm2_discord_servers.py
cat > /etc/systemd/system/tm2-discord.service <<UNIT
[Unit]
Description=TM2 PC open servers in Discord
After=network-online.target tm2-master.service
Wants=network-online.target

[Service]
ExecStart=/usr/bin/python3 /usr/local/bin/tm2_discord_servers.py
User=tm2master
StateDirectory=tm2-master
Restart=always
RestartSec=30

[Install]
WantedBy=multi-user.target
UNIT
systemctl daemon-reload
systemctl enable tm2-discord
systemctl restart tm2-discord
sleep 3
systemctl --no-pager status tm2-discord | head -5
echo "The Discord server list runs. Its log: journalctl -u tm2-discord -f"
