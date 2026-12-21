"""Privacy, delivery and consent regressions; no external network."""

import importlib.util
import json
import os
import tempfile
import unittest
from pathlib import Path
from unittest.mock import MagicMock, patch

SPEC = importlib.util.spec_from_file_location("telemetry", Path(__file__).parents[1] / "lib/telemetry.py")
telemetry = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(telemetry)


class TelemetryTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        env = patch.dict(os.environ, {"XDG_CONFIG_HOME": self.tmp.name}, clear=True)
        env.start()
        self.addCleanup(env.stop)
        self.event = telemetry.event_from_args(["doctor", "3dmark", "0.7.0", "1", "3000", "2", "1", "77"])

    def save_config(self, value):
        path = telemetry.config_path()
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(value))
        path.chmod(0o600)
        return path

    def test_saved_opt_out_does_not_send(self):
        self.save_config({"enabled": False})
        with patch.object(telemetry, "deliver") as send:
            self.assertEqual(telemetry.main(["telemetry", "emit"]), 0)
            send.assert_not_called()

    def test_default_is_enabled_without_config(self):
        self.assertTrue(telemetry.read_config()["enabled"])

    def test_omitted_enabled_sends_completion(self):
        self.save_config({})
        with patch.object(telemetry, "deliver") as send:
            self.assertEqual(
                telemetry.main(["telemetry", "emit", "doctor", "", "0.7.1", "0", "1000", "0", "0", "0"]),
                0,
            )
            send.assert_called_once()

    def test_env_opt_out_disables_default(self):
        os.environ["HELPER_TELEMETRY"] = "0"
        with patch.object(telemetry, "deliver") as send:
            self.assertEqual(telemetry.main(["telemetry", "emit"]), 0)
            send.assert_not_called()

    def test_env_can_reenable_saved_opt_out(self):
        self.save_config({"enabled": False})
        os.environ["HELPER_TELEMETRY"] = "1"
        self.assertTrue(telemetry.read_config()["enabled"])

    def test_env_kill_switch_overrides_saved_opt_in(self):
        self.save_config({"enabled": True})
        os.environ["HELPER_TELEMETRY"] = "0"
        self.assertFalse(telemetry.read_config()["enabled"])

    def test_string_false_does_not_enable(self):
        self.save_config({"enabled": "false"})
        self.assertFalse(telemetry.read_config()["enabled"])

    def test_shared_config_is_rejected(self):
        self.save_config({"enabled": True}).chmod(0o644)
        with self.assertRaises(ValueError):
            telemetry.read_config()

    def test_malformed_config_is_rejected(self):
        self.save_config([])
        with self.assertRaises(ValueError):
            telemetry.read_config()

    def test_payload_drops_arbitrary_text(self):
        secret = "/home/private/AAAAA-BBBBB-CCCCC token@example.com"
        event = telemetry.event_from_args([secret, secret, secret, secret, secret, secret, secret, secret])
        self.assertNotIn(secret, json.dumps(event))
        self.assertEqual(event["command"], "unknown")
        self.assertEqual(event["duration_ms"], 0)

    def test_diagnostics_can_fail_with_successful_shell_exit(self):
        event = telemetry.event_from_args(["doctor", "", "0.7.0", "0", "1000", "1", "0", "0"])
        self.assertEqual(event["outcome"], "failure")
        self.assertEqual(event["exit_code"], 0)

    def test_cancellation_is_not_an_error(self):
        event = telemetry.event_from_args(["install", "", "0.7.0", "130", "1000", "0", "0", "0"])
        with (
            patch.object(telemetry, "send_log", return_value=True),
            patch.object(telemetry, "send_error") as send,
        ):
            telemetry.deliver({}, event)
            send.assert_not_called()

    def test_both_destinations_attempted_independently(self):
        with (
            patch.object(telemetry, "send_log", side_effect=OSError),
            patch.object(telemetry, "send_error", return_value=True),
        ):
            self.assertEqual(telemetry.deliver({}, self.event), {"logs": False, "errors": True})

    def test_urls_reject_credential_leaks(self):
        for value in [
            "http://s1.eu.betterstackdata.com",
            "https://evil.com",
            "https://s1.eu.betterstackdata.com.evil.com",
            "https://s1.eu.betterstackdata.com?token=secret",
            "https://user@s1.eu.betterstackdata.com",
            "https://s1.eu.betterstackdata.com:abc",
            "https://s1.eu.betterstackdata.com/other",
        ]:
            self.assertFalse(telemetry.valid_url(value), value)
        self.assertTrue(telemetry.valid_url("https://s1.eu-central-1a.betterstackdata.com"))
        self.assertTrue(
            telemetry.valid_url("https://public@s1.eu-central-1a.betterstackdata.com/1", dsn=True)
        )

    def test_redirect_is_never_followed(self):
        self.assertIsNone(
            telemetry.NoRedirect().redirect_request(None, None, 302, "", {}, "https://evil.com")
        )

    def test_log_request_and_acceptance(self):
        opener = MagicMock()
        opener.open.return_value.__enter__.return_value.status = 202
        with patch.object(telemetry, "build_opener", return_value=opener):
            self.assertTrue(
                telemetry.send_log(
                    {"endpoint": "https://s1.eu.betterstackdata.com", "token": "testtoken123"}, self.event
                )
            )
        request = opener.open.call_args.args[0]
        self.assertEqual(json.loads(request.data)["duration_ms"], 3000)
        self.assertEqual(opener.open.call_args.kwargs["timeout"], 2)

    def test_default_dsn_needs_no_private_config(self):
        config = telemetry.read_config()
        self.assertTrue(config["enabled"])
        self.assertEqual(config["dsn"], telemetry.DEFAULT_DSN)
        self.assertNotIn("token", config)
        self.assertNotIn("endpoint", config)

    def test_custom_destinations_never_fall_back_to_default(self):
        for config in ({"dsn": ""}, {"endpoint": "https://invalid.example"}, {"token": "invalid"}):
            with self.subTest(config=config):
                self.save_config(config)
                self.assertNotEqual(telemetry.read_config().get("dsn"), telemetry.DEFAULT_DSN)

    def test_env_destination_overrides_bundled_default(self):
        os.environ["HELPER_BETTER_STACK_DSN"] = "https://custom@s1.eu.betterstackdata.com/1"
        self.assertEqual(telemetry.read_config()["dsn"], os.environ["HELPER_BETTER_STACK_DSN"])

    def test_log_envelope_is_typed_and_contains_no_exception(self):
        opener = MagicMock()
        opener.open.return_value.__enter__.return_value.status = 200
        self.event["private"] = "PRIVATE-SECRET"
        with patch.object(telemetry, "build_opener", return_value=opener):
            self.assertTrue(telemetry.send_log({"dsn": telemetry.DEFAULT_DSN}, self.event))
        request = opener.open.call_args.args[0]
        header, item, payload = map(json.loads, request.data.splitlines())
        self.assertEqual(item["type"], "log")
        self.assertEqual(item["item_count"], 1)
        self.assertEqual(item["content_type"], "application/vnd.sentry.items.log+json")
        self.assertEqual(item["length"], len(request.data.splitlines()[2]))
        log = payload["items"][0]
        self.assertIsInstance(log["timestamp"], float)
        self.assertEqual(log["trace_id"], self.event["event_id"])
        self.assertEqual(log["attributes"]["duration_ms"], {"type": "integer", "value": 3000})
        self.assertEqual(log["attributes"]["command"], {"type": "string", "value": "doctor"})
        self.assertNotIn("exception", payload)
        self.assertNotIn(b"PRIVATE-SECRET", request.data)
        self.assertNotIn("event_id", header)
        self.assertNotIn("Authorization", request.headers)
        self.assertIn("sentry_key=", request.get_header("X-sentry-auth"))
        self.assertTrue(request.full_url.endswith("/api/3006564/envelope/"))
        self.assertNotIn("@", request.full_url)
        self.assertEqual(opener.open.call_args.kwargs["timeout"], 2)

    def test_error_envelope_is_allowlisted_without_sdk(self):
        opener = MagicMock()
        opener.open.return_value.__enter__.return_value.status = 200
        self.event["user"] = {"name": "PRIVATE-USER"}
        with patch.object(telemetry, "build_opener", return_value=opener):
            self.assertTrue(telemetry.send_error({"dsn": telemetry.DEFAULT_DSN}, self.event))
        request = opener.open.call_args.args[0]
        header, item, payload = map(json.loads, request.data.splitlines())
        self.assertEqual(item["type"], "event")
        self.assertEqual(header["event_id"], payload["event_id"])
        self.assertEqual(payload, telemetry.error_event(self.event))
        self.assertEqual(payload["environment"], "production")
        self.assertNotIn(b"PRIVATE-USER", request.data)
        self.assertNotIn("user", payload)
        self.assertNotIn("server_name", payload)

    def test_connection_test_marks_error_as_verification(self):
        event = telemetry.event_from_args(["telemetry", "", "0.7.2", "0", "0", "0", "0", "0"])
        self.assertEqual(telemetry.error_event(event)["environment"], "verification")

    def test_bad_dsn_does_not_make_network_request(self):
        with patch.object(telemetry, "build_opener") as opener:
            for dsn in ("", "https://public@evil.example/1", "https://bad,key@s1.eu.betterstackdata.com/1"):
                self.assertFalse(telemetry.send_log({"dsn": dsn}, self.event))
                self.assertFalse(telemetry.send_error({"dsn": dsn}, self.event))
            opener.assert_not_called()

    def test_failed_legacy_destination_does_not_duplicate_to_public_dsn(self):
        with patch.object(telemetry, "send_envelope") as envelope:
            self.assertFalse(
                telemetry.send_log({"endpoint": "invalid", "dsn": telemetry.DEFAULT_DSN}, self.event)
            )
            envelope.assert_not_called()

    def test_non_success_status_is_not_accepted(self):
        opener = MagicMock()
        opener.open.return_value.__enter__.return_value.status = 429
        with patch.object(telemetry, "build_opener", return_value=opener):
            self.assertFalse(telemetry.send_log({"dsn": telemetry.DEFAULT_DSN}, self.event))
        opener.open.assert_called_once()


if __name__ == "__main__":
    unittest.main()
