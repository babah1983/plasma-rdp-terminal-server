#!/bin/bash
# Runs as the enrolled user, never as root. Only this user's files are written.
set -euo pipefail
port=$1
[[ $port =~ ^[0-9]+$ ]] && ((port >= 3391 && port <= 3410))
[[ $(id -u) -ge 1000 ]]
base=$HOME/.config/systemd/user
mkdir -p "$base/plasma-kwin_wayland.service.d" "$base/plasma-rdp-direct.service.d" \
    "$base/plasma-workspace-wayland.target.wants" "$HOME/.local/state/plasma-rdp-direct"
chmod 700 "$HOME/.local/state/plasma-rdp-direct"
# These are explicit experimental per-user settings, without root following
# user-controlled symlinks. Preserve the first config before opting into broker.
if [[ -f $HOME/.config/krdpserverrc && ! -e $HOME/.config/krdpserverrc.before-broker ]]; then
    cp -p "$HOME/.config/krdpserverrc" "$HOME/.config/krdpserverrc.before-broker"
fi
cat > "$HOME/.config/krdpserverrc" <<'CONFIG'
[General]
SystemUserEnabled=true
Users=
Autostart=false
CONFIG
chmod 600 "$HOME/.config/krdpserverrc"
cp /usr/local/share/plasma-rdp-broker/user-kwin.conf "$base/plasma-kwin_wayland.service.d/zz-broker.conf"
cat > "$base/plasma-rdp-direct.service.d/zz-broker.conf" <<CONFIG
[Service]
Environment=PLASMA_RDP_DIRECT_ADDRESS=127.0.0.1
Environment=PLASMA_RDP_DIRECT_PORT=$port
Environment=PLASMA_RDP_BROKER_ROOT_TRANSPORT=1
CONFIG
ln -sfn /etc/systemd/user/plasma-rdp-direct.service \
    "$base/plasma-workspace-wayland.target.wants/plasma-rdp-direct.service"
state=$HOME/.local/state/plasma-rdp-direct
if [[ ! -s $state/key.pem || ! -s $state/cert.pem ]]; then
    (umask 077; openssl req -x509 -newkey rsa:2048 -nodes -days 7 \
      -subj /CN=plasma-rdp-broker-lab -addext subjectAltName=IP:127.0.0.1 \
      -keyout "$state/key.pem" -out "$state/cert.pem" >/dev/null 2>&1)
fi
