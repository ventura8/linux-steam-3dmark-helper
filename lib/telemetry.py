#!/usr/bin/env python3
"""Opt-out, allowlisted command telemetry. No application output enters this module."""

import importlib.util
import json
import os
import re
import signal
import stat
import sys
import uuid
from datetime import datetime, timezone
from pathlib import Path
from urllib.parse import urlsplit
from urllib.request import HTTPRedirectHandler, Request, build_opener

SERVICE = "linux-steam-3dmark-helper"
COMMANDS = frozenset(
    [
        "install",
        "doctor",
        "deps",
        "install-steam",
        "login",
        "install-apps",
        "setup",
        "prefix",
        "key",
        "launch-options",
        "logs",
        "tests",
        "systeminfo",
        "shortcuts",
        "titlebar",
        "headless",
        "telemetry",
    ]
)
APPS = frozenset(["3dmark", "3dmark11", "pcmark10", "3dmark-demo", "pcmark10-demo"])
ENV_KEYS = {
    "HELPER_TELEMETRY": "enabled",
    "HELPER_BETTER_STACK_ENDPOINT": "endpoint",
    "HELPER_BETTER_STACK_TOKEN": "token",
    "HELPER_BETTER_STACK_DSN": "dsn",
}


def config_path():
    return Path(os.environ.get("XDG_CONFIG_HOME", str(Path.home() / ".config"))) / SERVICE / "telemetry.json"


def read_config():
    path = config_path()
    config = {}
    try:
        # Refuse shared or symlinked credentials; never execute configuration as shell code.
        with path.open("rb") as stream:
            mode = os.fstat(stream.fileno())
            if path.is_symlink() or mode.st_uid != os.getuid() or stat.S_IMODE(mode.st_mode) & 0o077:
                raise ValueError("Telemetry configuration must be owned by you and mode 600")
            config = json.loads(stream.read(16385))
            if not isinstance(config, dict):
                raise ValueError("Invalid telemetry configuration")
    except FileNotFoundError:
        pass
    for env, key in ENV_KEYS.items():
        if env in os.environ:
            config[key] = os.environ[env]
    enabled = config.get("enabled", True)
    config["enabled"] = enabled is True or enabled == "1"
    return config


def valid_url(value, *, dsn=False):
    """Restrict credentials to Better Stack HTTPS ingestion hosts."""
    if not isinstance(value, str):
        return False
    try:
        url = urlsplit(value)
        return bool(
            url.scheme == "https"
            and url.hostname
            and re.fullmatch(r"s\d+\.[a-z0-9-]+\.betterstackdata\.com", url.hostname, re.ASCII)
            and url.port in (None, 443)
            and not url.query
            and not url.fragment
            and not url.password
            and (
                (dsn and url.username and re.fullmatch(r"/\d+", url.path, re.ASCII))
                or (not dsn and not url.username and url.path in ("", "/"))
            )
        )
    except ValueError:
        return False


def integer(value, maximum):
    try:
        return max(0, min(int(value), maximum))
    except (ValueError, TypeError):
        return 0


def event_from_args(args):
    command, app, version, status, duration, failures, warnings, line = args
    command = command if command in COMMANDS else "unknown"
    status = integer(status, 255)
    failures = integer(failures, 10000)
    if status in (130, 143):
        outcome = "cancelled"
    elif status or failures:
        outcome = "failure"
    else:
        outcome = "success"
    return {
        "dt": datetime.now(timezone.utc).isoformat(),
        "service": SERVICE,
        "schema_version": 1,
        "event": "connection_test" if command == "telemetry" else "command_completed",
        "event_id": uuid.uuid4().hex,
        "message": f"{command}: {outcome}",
        "level": "error" if outcome == "failure" else "info",
        "command": command,
        "app": app if app in APPS else "unspecified",
        "release": version if re.fullmatch(r"\d+\.\d+\.\d+", version, re.ASCII) else "unknown",
        "outcome": outcome,
        "exit_code": status,
        "duration_ms": integer(duration, 604800000),
        "diagnostic_failures": failures,
        "warnings": integer(warnings, 10000),
        "failure_line": integer(line, 100000),
        "sample_rate": 1,
    }


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):  # noqa: PLR0913, PLR0917
        return None


def send_log(config, event):
    if not valid_url(config.get("endpoint")) or not isinstance(config.get("token"), str):
        return False
    token = config["token"]
    if not re.fullmatch(r"[A-Za-z0-9_-]{10,256}", token):
        return False
    request = Request(
        config["endpoint"],
        data=json.dumps(event).encode(),
        headers={"Authorization": f"Bearer {token}", "Content-Type": "application/json"},
        method="POST",
    )
    with build_opener(NoRedirect()).open(request, timeout=2) as response:
        return 200 <= response.status < 300


def error_event(event):
    kind = "TelemetryConnectionTest" if event["event"] == "connection_test" else "HelperCommandFailure"
    return {
        "event_id": event["event_id"],
        "timestamp": event["dt"],
        "level": "error",
        "platform": "other",
        "release": event["release"],
        "environment": "verification" if kind == "TelemetryConnectionTest" else "production",
        "fingerprint": [kind, event["command"], str(event["exit_code"]), str(event["failure_line"])],
        "exception": {"values": [{"type": kind, "value": event["message"]}]},
        "tags": {key: event[key] for key in ("command", "app", "outcome", "failure_line")},
        "extra": {key: event[key] for key in ("exit_code", "duration_ms", "diagnostic_failures", "warnings")},
    }


def send_error(config, event):
    if not valid_url(config.get("dsn"), dsn=True) or importlib.util.find_spec("sentry_sdk") is None:
        return False
    # Optional dependency, loaded only for error reports.
    import sentry_sdk  # noqa: PLC0415

    safe = error_event(event)
    client = sentry_sdk.Client(
        dsn=config["dsn"],
        default_integrations=False,
        auto_session_tracking=False,
        data_collection={"user_info": False, "stack_frame_variables": False, "frame_context_lines": 0},
        max_breadcrumbs=0,
        send_client_reports=False,
        traces_sample_rate=0,
        shutdown_timeout=2,
        # Replace SDK enrichment rather than attempting to redact unknown fields.
        before_send=lambda _event, _hint: error_event(event),
    )
    submitted = client.capture_event(safe)
    client.flush(timeout=2)
    client.close(timeout=0)
    # SDK submission isn't server-side confirmation; the test output makes this explicit.
    return submitted is not None


def deliver(config, event):
    results = {}
    for name, sender in (("logs", send_log), ("errors", send_error)):
        if name == "errors" and event["outcome"] != "failure" and event["event"] != "connection_test":
            continue
        try:
            results[name] = sender(config, event)
        except Exception:  # Telemetry failure must never become an application failure.
            results[name] = False
    return results


def main(argv):
    config = read_config()
    action = argv[1] if len(argv) > 1 else "status"
    if action == "status":
        print(
            json.dumps(
                {
                    "enabled": config["enabled"],
                    "logs_configured": valid_url(config.get("endpoint")) and bool(config.get("token")),
                    "errors_configured": valid_url(config.get("dsn"), dsn=True),
                    "errors_sdk_installed": importlib.util.find_spec("sentry_sdk") is not None,
                },
                indent=2,
            )
        )
        return 0
    if action not in ("emit", "test"):
        print("Use telemetry status or test; see docs/telemetry.md for configuration.", file=sys.stderr)
        return 2
    if not config["enabled"]:
        if action == "test":
            print("Telemetry is disabled. See docs/telemetry.md to re-enable reporting.", file=sys.stderr)
            return 1
        return 0
    args = argv[2:] if action == "emit" else ["telemetry", "", argv[2], "0", "0", "0", "0", "0"]
    event = event_from_args(args)
    results = deliver(config, event)
    if action == "test":
        print(json.dumps({"event_id": event["event_id"], "delivery": results}))
        print("Logs=true means HTTP accepted; errors=true means SDK submitted. Verify both in Better Stack.")
        return 0 if all(results.values()) else 1
    return 0


if __name__ == "__main__":
    # A hard total deadline also bounds DNS lookup and SDK shutdown on Linux.
    signal.alarm(6)
    try:
        sys.exit(main(sys.argv))
    except Exception:
        if len(sys.argv) > 1 and sys.argv[1] == "emit":
            sys.exit(0)
        print("Telemetry configuration or delivery failed; check docs/telemetry.md.", file=sys.stderr)
        sys.exit(1)
