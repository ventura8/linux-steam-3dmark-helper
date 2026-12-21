# Security

- The helper runs `sudo apt-get` only in `deps` / `install-steam`, with packages from your configured Ubuntu archives.
- Your 3DMark CD key is written only into the local Proton prefix registry. It is never printed in full, logged, or sent anywhere. `logs` does not include `user.reg`.
- Better Stack telemetry is enabled by default with a public submission-only DSN. Disable it with `HELPER_TELEMETRY=0` or saved `"enabled": false`. Only allowlisted command outcomes and numeric counters are sent; no raw output or CD key enters telemetry. Private Logs tokens and account-management credentials are never shipped. See [telemetry privacy](docs/telemetry.md).
- Steam config files are backed up (`*.3dmark-helper.bak`) before the first edit.
- No downloads from third-party hosts; Steam content comes through the Steam client.

Found a problem? Please open a private security advisory on GitHub (Security → Report a vulnerability) rather than a public issue.
