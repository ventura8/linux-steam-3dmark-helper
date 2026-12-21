# Better Stack errors and analytics

Telemetry is **enabled by default**, including on fresh installs. A bundled public, submission-only DSN
sends allowlisted command outcomes to the helper's Better Stack application in the EU.
No account, private Logs token, extra SDK, or hosted relay is required. The helper works when offline.
Help, version, status and unknown commands send nothing.

## Opt out

Set `HELPER_TELEMETRY=0` for a command, or export it in your shell profile to disable reporting persistently.
Alternatively, save `{"enabled": false}` in the private configuration file described below; this disables
reporting across shells for this user. Existing saved opt-outs remain honored.
Omitting `enabled` enables reporting; `HELPER_TELEMETRY=1` explicitly re-enables it.

## Configuration and verification

No configuration is needed for the default application. To opt out or use your own application, create
`${XDG_CONFIG_HOME:-$HOME/.config}/linux-steam-3dmark-helper/telemetry.json` privately:

```bash
install -d -m 700 "${XDG_CONFIG_HOME:-$HOME/.config}/linux-steam-3dmark-helper"
umask 077
editor "${XDG_CONFIG_HOME:-$HOME/.config}/linux-steam-3dmark-helper/telemetry.json"
```

For your own application, use its Sentry-compatible public DSN:

```json
{
  "dsn": "https://PUBLIC_KEY@sAPPLICATION.eu-central-1a.betterstackdata.com/APPLICATION"
}
```

The file must be owned by your user, mode 600, and not a symlink. It is parsed as JSON, never executed.
Environment overrides are `HELPER_TELEMETRY=1|0`, `HELPER_BETTER_STACK_DSN`,
`HELPER_BETTER_STACK_ENDPOINT` and `HELPER_BETTER_STACK_TOKEN`.
The bundled DSN has submission access, not access to read data or manage the account.
Private Logs bearer tokens and management API credentials are never bundled.

Legacy HTTP Logs configuration with `endpoint` and `token` remains supported. Those explicit settings
select HTTP Logs instead of DSN Logs; there is no duplicate sending or fallback if they fail.
If any destination field is set, the bundled DSN is not implicitly added: a custom Logs-only destination
will not also send Errors to the maintainer's application. Set `dsn` explicitly to enable Errors there.
An empty or invalid explicit DSN also prevents fallback to the default application.

Both Logs and Errors now use Python's standard library. The old optional telemetry virtual environment
is no longer used and can be removed after upgrading if it was created only for this helper.

```bash
3dmark-helper telemetry status
3dmark-helper telemetry test
```

For a source checkout, use `./3dmark-helper.sh` instead of `3dmark-helper`.
The connection test deliberately creates a `TelemetryConnectionTest` error in the `verification` environment,
plus a `connection_test` log with the same event ID. A true delivery result means HTTP acceptance, not proof
of storage. Verify both destinations by event ID before relying on alerts.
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
Both envelope payloads are constructed from explicit field allowlists; no SDK enrichment is performed.
Better Stack necessarily receives the connecting network address. No user identity is included in the payload.
The maintainer application removes ingestion-added `user` fields from new Logs and Errors using server-side
transformations, while preserving the existing error-grouping transformation. Custom applications need their
own equivalent transformation if they also want to discard provider-added user/IP data.

Failures are grouped by command, exit code and source line. A diagnostic failure can have shell exit code 0;
its `outcome` still becomes `failure`. Interruptions use exit code 130 or 143 and are not sent as Errors.
This reports helper command outcomes, not crashes inside Steam, Proton, or benchmark processes launched separately.
Subshell warnings and failures may not contribute to the main-shell counters. SIGKILL and power loss cannot report.

Delivery is best effort: at most one Logs request and one Errors request per command, each with a two-second
HTTP timeout and a six-second total process deadline. There are no automatic retries.
Reports do not retry on later commands and there is no disk queue.
Redirects are refused for both transports; endpoints must be Better Stack HTTPS ingestion hosts.
The original command exit status and output are preserved. Telemetry may add up to six seconds at shutdown.
Per-invocation bounds are not an account-wide ingestion or spending cap.

## Analytics and operations

Filter on `event = command_completed` to exclude connection tests. Compare counts and failure rates by
`command`, `app`, and `release`; inspect average/maximum `duration_ms`, diagnostic failures and warnings.
These measure reported invocations, **not unique users**. They are limited to installations with reporting enabled and
successful network delivery. Low counts do not prove reliability.

The default DSN sends structured `log` envelope items to the application's Logs collection. Better Stack
stores their fields under `raw.attributes`, with the message at `raw.message`. These are separate from
`event` envelope items, which populate Errors only for failures and explicit connection tests.
The log's `trace_id` equals the random per-event ID; it does not identify a user or installation.

Application metrics have a fixed schema. Command outcomes and durations in custom log attributes must be
queried in Logs/Explore; they are not automatically available as dashboard labels or numeric metrics.
The default application's overview uses supported metrics; detailed analytics use saved Explore queries.
For legacy HTTP Logs sources, extract low-cardinality labels for `event`, `command`, `outcome`, `app`, `release`,
and numeric aggregates for duration and diagnostic counts. Never extract `event_id` as a metrics label.
Keep legacy source charts distinct from application analytics to avoid missing or double-counting traffic.

Maintainer views, available to the Better Stack team:

- [Application overview](https://telemetry.betterstack.com/team/t657889/dashboards/1259983)
- [Command outcomes and durations](https://telemetry.betterstack.com/team/t657889/explore-logs/953915/edit)
- [Command outcome trends](https://telemetry.betterstack.com/team/t657889/explore-logs/953916/edit)
- [Usage by release](https://telemetry.betterstack.com/team/t657889/explore-logs/953917/edit)
- [Legacy HTTP analytics](https://telemetry.betterstack.com/team/t657889/dashboards/1259628)

The overview counts received Logs including connection tests and separates production from verification Errors.
The detailed command queries exclude connection tests. Application Logs counters cannot be grouped by the
custom command attributes; error environment and release labels apply to the exception metrics.

Keep production alerts separate from the `verification` Errors environment. Validate thresholds against actual
usage and investigate error groups with their matching release and source line; do not alert on every warning.

Implementation lessons came from RoRadio's `RoRadio/Core/Analytics.cs` and Whisper Pro ASR's
`modules/monitoring/error_reporting.py`, `modules/core/betterstack_logs.py` and `modules/monitoring/handled.py`:
separate Errors from analytics, separate credentials, retain numeric fields, allowlist payloads, bound shutdown,
and verify ingestion independently. This CLI intentionally uses one report per command instead of their
long-lived application queues and high-volume sampling. Geekbench and ASUS ZenBook Linux Tools independently
verified the public-DSN structured Logs route; this helper verifies it against its own application.

See [Better Stack HTTP ingestion](https://betterstack.com/docs/logs/ingesting-data/http/logs/),
[Sentry SDK compatibility](https://betterstack.com/docs/errors/collecting-errors/sentry-sdk/), and
[structured log envelopes](https://develop.sentry.dev/sdk/telemetry/logs/).
