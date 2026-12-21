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

    def test_error_sdk_enrichment_is_removed(self):
        sdk = MagicMock()
        with (
            patch.dict("sys.modules", {"sentry_sdk": sdk}),
            patch.object(telemetry.importlib.util, "find_spec", return_value=True),
        ):
            self.assertTrue(
                telemetry.send_error({"dsn": "https://public@s1.eu.betterstackdata.com/1"}, self.event)
            )
        options = sdk.Client.call_args.kwargs
        safe = options["before_send"](
            {"user": "private", "server_name": "hostname", "extra": {"token": "secret"}}, {}
        )
        self.assertNotIn("private", json.dumps(safe))
        self.assertNotIn("secret", json.dumps(safe))
        self.assertNotIn("hostname", json.dumps(safe))
        self.assertFalse(options["default_integrations"])
        sdk.Client.return_value.flush.assert_called_once_with(timeout=2)

    @unittest.skipUnless(importlib.util.find_spec("sentry_sdk"), "optional SDK not installed")
    def test_real_sdk_serializes_only_safe_fields(self):
        import sentry_sdk
        from sentry_sdk.transport import Transport

        envelopes = []

        class CaptureTransport(Transport):
            def capture_envelope(self, envelope):
                # Exercise the actual JSON serializer, not just the callback.
                envelopes.append(envelope.serialize())

        real_client = sentry_sdk.Client

        def client(**kwargs):
            return real_client(**kwargs, transport=CaptureTransport, server_name="PRIVATE-HOSTNAME")

        with patch.object(sentry_sdk, "Client", side_effect=client):
            self.assertTrue(
                telemetry.send_error({"dsn": "https://public@s1.eu.betterstackdata.com/1"}, self.event)
            )
        self.assertEqual(len(envelopes), 1)
        self.assertNotIn(b"PRIVATE-HOSTNAME", envelopes[0])
        payload = json.loads(envelopes[0].splitlines()[2])
        self.assertEqual(set(payload), set(telemetry.error_event(self.event)))
        self.assertEqual(payload["extra"]["duration_ms"], 3000)
        self.assertEqual(payload["exception"]["values"][0]["type"], "HelperCommandFailure")


if __name__ == "__main__":
    unittest.main()
