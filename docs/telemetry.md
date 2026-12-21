# Better Stack errors and analytics

Telemetry is **enabled by default** when ingestion credentials are configured. The helper works without an account or network access to Better Stack.
Reporting-enabled commands send one completion event; help, version, status and unknown commands send nothing.
`HELPER_TELEMETRY=0` disables reporting regardless of saved settings. No credentials ship in the repository or release packages.

## Opt out

Set `HELPER_TELEMETRY=0` for a command, or export it in your shell profile to disable reporting persistently.
Alternatively, set `"enabled": false` in the private configuration file below. Existing saved opt-outs remain honored.
Omitting `enabled` enables reporting; `HELPER_TELEMETRY=1` explicitly re-enables it.
Missing ingestion credentials still prevent delivery; enabling reporting does not provision a Better Stack account.

## Configure

Create an HTTP Logs source and a Python Errors application in Better Stack, preferably correlated in the same region.
Use the source's HTTPS ingestion endpoint and token for Logs, and the application's Sentry-compatible DSN for Errors.
These are separate credentials. A team management API token is never needed by the helper.

Create `${XDG_CONFIG_HOME:-$HOME/.config}/linux-steam-3dmark-helper/telemetry.json` privately:

```bash
install -d -m 700 "${XDG_CONFIG_HOME:-$HOME/.config}/linux-steam-3dmark-helper"
umask 077
editor "${XDG_CONFIG_HOME:-$HOME/.config}/linux-steam-3dmark-helper/telemetry.json"
```

Use this structure, replacing the placeholders with your source details:

```json
{
  "enabled": true,
  "endpoint": "https://sSOURCE.eu-central-1a.betterstackdata.com",
  "token": "YOUR_LOGS_INGESTION_TOKEN",
  "dsn": "https://PUBLIC_KEY@sAPPLICATION.eu-central-1a.betterstackdata.com/APPLICATION"
}
```

The file must be owned by your user, mode 600, and not a symlink. It is parsed as JSON, never executed.
Environment overrides are `HELPER_TELEMETRY=1|0`, `HELPER_BETTER_STACK_ENDPOINT`,
`HELPER_BETTER_STACK_TOKEN` and `HELPER_BETTER_STACK_DSN`. Do not put credentials in command arguments or shell history.

Structured Logs use Python's standard library. For native grouped Errors, install the optional official SDK in a private environment:

```bash
python3 -m venv "${XDG_DATA_HOME:-$HOME/.local/share}/linux-steam-3dmark-helper/telemetry-venv"
"${XDG_DATA_HOME:-$HOME/.local/share}/linux-steam-3dmark-helper/telemetry-venv/bin/pip" install sentry-sdk==3.1.0
3dmark-helper telemetry status
3dmark-helper telemetry test
```

For a source checkout, use `./3dmark-helper.sh` instead of `3dmark-helper`. On Ubuntu, `python3-venv` may need installing first.
The helper automatically uses that private environment when present, otherwise the system Python.
The pinned optional dependency also lives in `lib/requirements-telemetry.txt`.

The connection test deliberately creates a `TelemetryConnectionTest` error in the `verification` environment,
plus a `connection_test` log with the same event ID. Logs acceptance is an HTTP acknowledgment; SDK submission is
not proof that an error was stored. Verify both destinations by event ID before relying on alerts.
Missing SDK or credentials are shown by `telemetry status` and cause the explicit test to fail.
Normal helper commands keep their original result even if reporting fails.

## Data and limits

Only the following fields leave the helper:

| Field | Meaning |
| --- | --- |
| `service`, `schema_version`, `release` | Fixed service, schema 1 and validated helper version |
| `event`, `event_id`, `dt` | Completion or connection test, random per-event ID and UTC time |
| `command`, `app` | Allowlisted command and product; unknown arguments are discarded |
| `outcome`, `exit_code`, `level`, `message` | Success, failure or cancellation; numeric shell status and fixed message |
| `duration_ms` | Elapsed command time, measured at one-second resolution |
| `diagnostic_failures`, `warnings` | Counts observed in the main shell, including handled diagnostic failures |
| `failure_line` | First unhandled Bash failure line, when available; 0 otherwise |
| `sample_rate` | 1: every reporting-enabled completion is attempted |

There are **no CD keys, command arguments, usernames, hostnames, persistent installation IDs, Steam IDs,
paths, environment variables, raw logs, screenshots, benchmark results, exception text or stack locals**.
The Errors SDK's enriched event is replaced with an allowlisted payload before sending.
Better Stack necessarily receives the connecting network address. No user identity is included in the payload.

Failures are grouped by command, exit code and source line. A diagnostic failure can have shell exit code 0;
its `outcome` still becomes `failure`. Interruptions use exit code 130 or 143 and are not sent as Errors.
This reports helper command outcomes, not crashes inside Steam, Proton, or benchmark processes launched separately.
Subshell warnings and failures may not contribute to the main-shell counters. SIGKILL and power loss cannot report.

Delivery is best effort: one submission per destination, a two-second Logs HTTP timeout, a two-second SDK flush and a
six-second total process deadline. The SDK may retry connections within that deadline.
Reports do not retry on later commands and there is no disk queue.
Redirects are refused for Logs; endpoints must be Better Stack HTTPS ingestion hosts.
The original command exit status and output are preserved. Telemetry may add up to six seconds at shutdown.
Per-invocation bounds are not an account-wide ingestion or spending cap.

## Analytics and operations

Filter on `event = command_completed` to exclude connection tests. Compare counts and failure rates by
`command`, `app`, and `release`; inspect average/maximum `duration_ms`, diagnostic failures and warnings.
These measure reported invocations, **not unique users**. They are limited to configured installations with reporting enabled and
successful network delivery. Low counts do not prove reliability.

For persistent dashboards, extract low-cardinality labels for `event`, `command`, `outcome`, `app`, `release`,
and numeric aggregates for duration and diagnostic counts. Never extract `event_id` as a metrics label.
Better Stack dashboards query metrics, while Explore queries raw logs. Configure extraction before verifying
charts because new-data rules do not backfill old events.

Keep production alerts separate from the `verification` Errors environment. Validate thresholds against actual
usage and investigate error groups with their matching release and source line; do not alert on every warning.

Implementation lessons came from RoRadio's `RoRadio/Core/Analytics.cs` and Whisper Pro ASR's
`modules/monitoring/error_reporting.py`, `modules/core/betterstack_logs.py` and `modules/monitoring/handled.py`:
separate Errors from analytics, separate credentials, retain numeric fields, allowlist payloads, bound shutdown,
and verify ingestion independently. This CLI intentionally uses one report per command instead of their
long-lived application queues and high-volume sampling.

See [Better Stack HTTP ingestion](https://betterstack.com/docs/logs/ingesting-data/http/logs/),
[Sentry SDK compatibility](https://betterstack.com/docs/errors/collecting-errors/sentry-sdk/), and
[SDK options](https://docs.sentry.io/platforms/python/configuration/options/).
