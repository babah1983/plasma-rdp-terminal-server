#!/bin/bash
# SPDX-License-Identifier: MIT
# Laboratory TLS issuer. Root keeps the issuer key; each user keeps their own key.
set -euo pipefail
[[ $(id -u) == 0 ]] || { echo 'Run as root inside the test container.' >&2; exit 2; }
(( $# == 2 )) || { echo 'Usage: issue-session-certificate.sh USER PUBLIC_IP' >&2; exit 2; }
name=$1
address=$2
[[ $name =~ ^[a-z_][a-z0-9_-]{0,31}$ ]]
(( $(id -u "$name") >= 1000 ))
id -Gn "$name" | tr ' ' '\n' | grep -qx plasma-rdp-users
id -Gn "$name" | tr ' ' '\n' | grep -qx plasma-rdp-render
# This lab profile accepts literal addresses, matching its listen address/SAN.
address=$(python3 -c 'import ipaddress,sys; print(ipaddress.ip_address(sys.argv[1]))' "$address")
issuer=/etc/plasma-rdp-broker/cert.pem
issuer_key=/etc/plasma-rdp-broker/key.pem
openssl x509 -in "$issuer" -checkend 86400 -noout >/dev/null || {
    echo 'Issuer expires within a day; renew the lab issuer before signing.' >&2; exit 1;
}
days=$(openssl x509 -in "$issuer" -enddate -noout | python3 -c '
import datetime,sys
end=datetime.datetime.strptime(sys.stdin.read().strip().split("=",1)[1], "%b %d %H:%M:%S %Y %Z").replace(tzinfo=datetime.timezone.utc)
print(min(6, int((end-datetime.datetime.now(datetime.timezone.utc)).total_seconds()//86400)))')
(( days >= 1 ))
work=$(mktemp -d /run/plasma-rdp-cert.XXXXXX)
trap 'rm -rf -- "$work"' EXIT
# Never open a user-controlled path as root. CSR generation and certificate
# installation run under that user's UID, including any symlink resolution.
runuser -u "$name" -- sh -eu -c '
    umask 077
    state=$HOME/.local/state/plasma-rdp-direct
    mkdir -p "$state"
    chmod 700 "$state"
    if [ ! -s "$state/key.pem" ]; then
        openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048 -out "$state/key.pem" 2>/dev/null
    fi
    openssl req -new -key "$state/key.pem" -subj /CN=plasma-rdp-session
' > "$work/request.pem"
printf 'subjectAltName=IP:%s\nbasicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature,keyEncipherment\nextendedKeyUsage=serverAuth\n' "$address" > "$work/extensions"
# Ignore requested extensions; root defines the complete leaf identity/purpose.
openssl x509 -req -in "$work/request.pem" -CA "$issuer" -CAkey "$issuer_key" \
    -set_serial "0x$(openssl rand -hex 16)" -days "$days" -subj "/CN=$address" \
    -extfile "$work/extensions" -out "$work/leaf.pem" 2> "$work/sign.log"
openssl verify -CAfile "$issuer" -verify_ip "$address" "$work/leaf.pem"
cat "$work/leaf.pem" "$issuer" | runuser -u "$name" -- sh -eu -c '
    umask 077
    state=$HOME/.local/state/plasma-rdp-direct
    if [ -s "$state/cert.pem" ] && [ ! -e "$state/cert.pem.before-issuer" ]; then
        cp -p "$state/cert.pem" "$state/cert.pem.before-issuer"
    fi
    cat > "$state/cert.pem.new"
    mv -f "$state/cert.pem.new" "$state/cert.pem"
'
printf 'Issued TLS leaf for %s at %s (%s days). Restart only its KRdp when ready.\n' "$name" "$address" "$days"
