#!/usr/bin/env bash
# Private PKI for the QUIC gameplay listener (Shared/transport of the San Andreas Online server).
#
#   server CA   signs the host certificate only. Its public certificate is embedded in the app
#               (AndroidInstallCredential.SERVER_CA_PEM). Keep server-ca.key OFFLINE.
#   install CA  signs one short-lived client certificate per app install (enroll_server.py).
#               The server trusts it through <mobile_quic_client_ca>install-ca.pem</mobile_quic_client_ca>.
#
# Usage: tools/quic/make-pki.sh <output dir> <ip> [dns name]
# Writes keys with mode 600. Never commit the output directory.
set -euo pipefail

out=${1:?output directory}
ip=${2:?server ip}
dns=${3:-}
mkdir -p "$out"
chmod 700 "$out"
cd "$out"

if [[ ! -f server-ca.key ]]; then
  openssl ecparam -name prime256v1 -genkey -noout -out server-ca.key
  openssl req -new -x509 -key server-ca.key -sha256 -days 3650 -subj "/CN=SA Online Private Server CA" \
    -addext "basicConstraints=critical,CA:TRUE,pathlen:0" -addext "keyUsage=critical,keyCertSign,cRLSign" \
    -out server-ca.pem
fi
if [[ ! -f install-ca.key ]]; then
  openssl ecparam -name prime256v1 -genkey -noout -out install-ca.key
  openssl req -new -x509 -key install-ca.key -sha256 -days 3650 -subj "/CN=SA Online Private Install CA" \
    -addext "basicConstraints=critical,CA:TRUE,pathlen:0" -addext "keyUsage=critical,keyCertSign,cRLSign" \
    -out install-ca.pem
fi

san="IP:$ip"
[[ -n "$dns" ]] && san="$san,DNS:$dns"
openssl ecparam -name prime256v1 -genkey -noout -out quic-server.key
openssl req -new -key quic-server.key -subj "/CN=$ip" -out quic-server.csr
printf 'basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\nextendedKeyUsage=serverAuth\nsubjectAltName=%s\n' "$san" > server.ext
openssl x509 -req -in quic-server.csr -CA server-ca.pem -CAkey server-ca.key -CAcreateserial -sha256 -days 730 \
  -extfile server.ext -out quic-server.pem
rm -f quic-server.csr server.ext server-ca.srl
chmod 600 ./*.key
openssl verify -CAfile server-ca.pem quic-server.pem
openssl x509 -in quic-server.pem -noout -subject -ext subjectAltName -enddate
