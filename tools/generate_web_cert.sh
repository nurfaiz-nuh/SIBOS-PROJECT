#!/usr/bin/env bash
set -euo pipefail

# Generate a local CA (first setup) and an ESP32 HTTPS server certificate.
# The server private key is embedded in firmware. Use a unique key per device.
# Import ca.crt into the browser OS trust store and reserve the IP in your router.

MODE="initial"
DEVICE_IP=""
if [[ $# -eq 1 ]]; then
    DEVICE_IP="$1"
elif [[ $# -eq 2 && "$1" == "--reissue-server" ]]; then
    MODE="reissue"
    DEVICE_IP="$2"
else
    echo "Usage: $0 <device-ip-address>" >&2
    echo "       $0 --reissue-server <new-device-ip-address>" >&2
    exit 2
fi

if [[ ! "$DEVICE_IP" =~ ^[0-9]{1,3}(\.[0-9]{1,3}){3}$ ]]; then
    echo "Expected an IPv4 address, received: $DEVICE_IP" >&2
    exit 2
fi
IFS='.' read -r -a OCTETS <<< "$DEVICE_IP"
for OCTET in "${OCTETS[@]}"; do
    if (( 10#$OCTET > 255 )); then
        echo "Invalid IPv4 address: $DEVICE_IP" >&2
        exit 2
    fi
done

CERT_DIR="$(cd "$(dirname "$0")/.." && pwd)/components/web_server/certs"
mkdir -p "$CERT_DIR"

if [[ "$MODE" == "initial" ]]; then
    if [[ -e "$CERT_DIR/ca.key" || -e "$CERT_DIR/server.key" ||
          -e "$CERT_DIR/ca.crt" || -e "$CERT_DIR/server.crt" ]]; then
        echo "Certificate files already exist. Use --reissue-server to renew only the leaf certificate." >&2
        exit 1
    fi
else
    if [[ ! -s "$CERT_DIR/ca.key" || ! -s "$CERT_DIR/ca.crt" ]]; then
        echo "Existing ca.key and ca.crt are required for server-certificate renewal." >&2
        exit 1
    fi
fi

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

if [[ "$MODE" == "initial" ]]; then
    openssl ecparam -name prime256v1 -genkey -noout -out "$TMP_DIR/ca.key"
    openssl req -x509 -new -sha256 -days 3650 -key "$TMP_DIR/ca.key" \
        -out "$TMP_DIR/ca.crt" -subj "/CN=SIBOS Local Device CA" \
        -addext "basicConstraints=critical,CA:TRUE,pathlen:0" \
        -addext "keyUsage=critical,keyCertSign,cRLSign" \
        -addext "subjectKeyIdentifier=hash"
    CA_CERT="$TMP_DIR/ca.crt"
    CA_KEY="$TMP_DIR/ca.key"
else
    CA_CERT="$CERT_DIR/ca.crt"
    CA_KEY="$CERT_DIR/ca.key"
fi

openssl ecparam -name prime256v1 -genkey -noout -out "$TMP_DIR/server.key"
openssl req -new -sha256 -key "$TMP_DIR/server.key" \
    -out "$TMP_DIR/server.csr" -subj "/CN=SIBOS ESP32-S3"

cat > "$TMP_DIR/server.ext" <<EOF
basicConstraints=critical,CA:FALSE
keyUsage=critical,digitalSignature,keyAgreement
extendedKeyUsage=serverAuth
subjectKeyIdentifier=hash
authorityKeyIdentifier=keyid,issuer
subjectAltName=IP:${DEVICE_IP},DNS:sibos.local
EOF

openssl x509 -req -in "$TMP_DIR/server.csr" -CA "$CA_CERT" -CAkey "$CA_KEY" \
    -CAcreateserial -CAserial "$TMP_DIR/ca.srl" \
    -out "$TMP_DIR/server.crt" -days 825 -sha256 -extfile "$TMP_DIR/server.ext"

if [[ "$MODE" == "initial" ]]; then
    install -m 600 "$TMP_DIR/ca.key" "$CERT_DIR/ca.key"
    install -m 644 "$TMP_DIR/ca.crt" "$CERT_DIR/ca.crt"
fi
install -m 600 "$TMP_DIR/server.key" "$CERT_DIR/server.key"
install -m 644 "$TMP_DIR/server.crt" "$CERT_DIR/server.crt"

echo "Generated HTTPS certificate for IP ${DEVICE_IP} and DNS sibos.local"
echo "Import or retain trust for: ${CERT_DIR}/ca.crt"
echo "Embedded files: ${CERT_DIR}/server.crt and server.key"
