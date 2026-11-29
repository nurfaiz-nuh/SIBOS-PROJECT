# Generated TLS material (local only)

This directory is for local certificate-generation output used by the planned HTTPS version.

Run `tools/generate_web_cert.sh <device-ip-address>` to create a local CA and a device certificate, or use `--reissue-server <new-ip>` to renew the device certificate with the existing CA.

Generated files are ignored by Git. Never publish `ca.key` or `server.key`. Keep the CA signing key private and backed up securely. The public certificate files are also kept out of the source repository because they identify a particular development network/device.

The current firmware uses plain HTTP and does not require any file in this directory.
