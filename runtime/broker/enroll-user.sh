#!/bin/bash
# Explicit administrator enrollment; does not create accounts or set passwords.
set -euo pipefail
[[ $(id -u) == 0 ]] || { echo 'Run as root inside the test container.' >&2; exit 2; }
(( $# > 0 )) || { echo 'Usage: enroll-user.sh USER [USER...]' >&2; exit 2; }
umask 077
install -d -m700 /var/lib/plasma-rdp-broker/enrollment-backups
getent group plasma-rdp-render >/dev/null
getent group plasma-rdp-users >/dev/null || groupadd plasma-rdp-users
for name in "$@"; do
    [[ $name =~ ^[a-z_][a-z0-9_-]{0,31}$ ]] || { echo 'Unsupported account name.' >&2; exit 2; }
    uid=$(id -u "$name")
    (( uid >= 1000 )) || { echo 'System accounts cannot be enrolled.' >&2; exit 2; }
    backup=/var/lib/plasma-rdp-broker/enrollment-backups
    if [[ ! -e $backup/$name.tcb-acl ]]; then
        getfacl -p /etc/tcb > "$backup/$name.tcb-acl"
        id "$name" > "$backup/$name.groups"
    fi
    usermod -aG plasma-rdp-users,plasma-rdp-render "$name"
    # Migrate the earlier direct-PAM lab: do not let users access TCB directly.
    # The root frontend performs PAM; backend requires root loopback plus a one-use TLS credential.
    if getfacl -cp /etc/tcb | grep -q "^user:$name:"; then
        setfacl -x "u:$name" /etc/tcb
    fi
    # On-demand desktops must not be enabled at boot. Existing session stays up.
    systemctl disable "plasma-rdp-session@$name.service"
    printf 'Enrolled %s (uid %s); next RDP login starts or reuses its desktop.\n' "$name" "$uid"
done
