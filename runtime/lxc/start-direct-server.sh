#!/bin/sh
set -eu
# Without --username/--password KRdp reads SystemUserEnabled from krdpserverrc
# and checks the current account through PAM. No static transport password.
exec /opt/system-krdp-display/bin/krdpserver --plasma --monitor 0 \
    --address "${PLASMA_RDP_DIRECT_ADDRESS:-127.0.0.1}" \
    --port "${PLASMA_RDP_DIRECT_PORT:-3389}" \
    --certificate "$PWD/cert.pem" --certificate-key "$PWD/key.pem"
