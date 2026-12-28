# Security Policy

## Supported Versions
Security fixes are applied to the latest release on the `main` branch for both **LILYGO T-Deck Plus** and **Heltec WiFi LoRa 32 V3**.

## Reporting a Vulnerability
Please **do not** open a public GitHub issue for security vulnerabilities (cryptographic weaknesses, authentication bypasses, remote code execution, or OTA integrity flaws).

Instead, report vulnerabilities privately via:
- **GitHub Security Advisories** (Repository → Security → Advisories → *Report a vulnerability*), or
- Contact **Devsec AI** (`@devsec_ai` / `https://offgrid.devsecai.sh`).

Include:
1. Affected version (`vX.Y.Z`) and board target (`tdeck_plus` or `heltec_v3`).
2. Steps to reproduce or proof-of-concept packet/request.
3. Estimated impact and any suggested remediation.

We aim to acknowledge reports within 72 hours and ship a verified OTA patch promptly.

## Security Design Overview
- **LoRa Cryptography:**
  - **MeshCore:** Ed25519 identity signatures, X25519 ECDH shared secrets for DMs, AES-128 + HMAC-SHA256 channel/DM authentication.
  - **Meshtastic:** AES-128/256-CTR channel encryption and Curve25519 + AES-CCM PKC direct messages.
  - **Secure Notes:** Independent end-to-end encrypted payload framing across MeshCore, Meshtastic, and Raw LoRa.
- **Local Web Console:**
  - Optional PIN login with session token authentication (`X-OffGrid-Token` / `HttpOnly` cookie).
  - Secrets (Wi-Fi passwords, MQTT passwords, AI API keys, repeater admin passphrases) are stored in ESP32 NVS, masked in status responses, and omitted from JSON backup exports (`"secretsOmitted": true`).
- **OTA Integrity & Rollback:**
  - Wi-Fi OTA supports SHA-256 verification before activating the alternate `app0`/`app1` partition, with automatic health-gated rollback if the new image fails to boot cleanly.
- **TLS Verification:**
  - Outbound HTTPS (AI Agent Mode) validates server certificates using the ESP-IDF root CA certificate bundle (`esp_crt_bundle`) and enforces HTTPS for all non-LAN endpoints.
