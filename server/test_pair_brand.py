#!/usr/bin/env python3
"""Unit tests for OEM brand and MAC case handling in server/pair.py and server/vidaa_server.py."""
import hashlib
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import MagicMock, patch

sys.path.insert(0, str(Path(__file__).resolve().parent))

import pair  # noqa: E402
import vidaa_server  # noqa: E402


FIXED_TS = 1700000000


class PairBrandTests(unittest.TestCase):
    def _expected_password(self, ts, salt):
        digit_sum = sum(int(c) for c in str(ts)) % 10
        salt_hash = hashlib.md5(f"his{digit_sum}{salt}".encode()).hexdigest().upper()
        return hashlib.md5(f"{ts}${salt_hash[:6]}".encode()).hexdigest().upper()

    def test_creds_brands_and_profiles(self):
        mac = "AA:BB:CC:DD:EE:FF"
        digest = hashlib.md5(f"{pair.CLIENT_ID_PATTERN}${mac}".encode()).hexdigest().upper()
        with patch.object(pair.time, "time", return_value=FIXED_TS):
            for brand in ("his", "tos", "tve", "wel"):
                cid, user, pw = pair.creds("modern", mac=mac, brand=brand)
                self.assertEqual(cid, f"{mac}${brand}${digest[:6]}_vidaacommon_001")
                self.assertEqual(user, f"{brand}${FIXED_TS ^ pair.XOR_MASK}")
                self.assertEqual(pw, self._expected_password(FIXED_TS, pair.MODERN_SALT))

                cid_m, user_m, pw_m = pair.creds("middle", mac=mac, brand=brand)
                self.assertEqual(cid_m, f"{mac}${brand}${digest[:6]}_vidaacommon_001")
                self.assertEqual(user_m, f"{brand}${FIXED_TS ^ pair.XOR_MASK}")
                self.assertEqual(pw_m, self._expected_password(FIXED_TS, pair.STANDARD_SALT))

                cid_s, user_s, pw_s = pair.creds("standard", mac=mac, brand=brand)
                self.assertEqual(cid_s, f"{mac}${brand}${digest[:6]}_vidaacommon_001")
                self.assertEqual(user_s, f"{brand}${FIXED_TS}")
                self.assertEqual(pw_s, self._expected_password(FIXED_TS, pair.STANDARD_SALT))

                cid_l, user_l, pw_l = pair.creds("legacy", mac=mac, brand=brand)
                self.assertEqual(cid_l, f"{mac}${brand}${digest[:6]}_vidaacommon_001")
                self.assertEqual(user_l, "hisenseservice")
                self.assertEqual(pw_l, "multimqttservice")

    def test_creds_normalizes_brand_and_auto_fallback(self):
        with patch.object(pair.time, "time", return_value=FIXED_TS):
            cid_tos, user_tos, _ = pair.creds("modern", mac="aa:bb:cc:dd:ee:ff", brand="  TOS ")
            self.assertIn("$tos$", cid_tos)
            self.assertTrue(cid_tos.startswith("AA:BB:CC:DD:EE:FF$"))
            self.assertTrue(user_tos.startswith("tos$"))

            cid_auto, user_auto, _ = pair.creds("standard", mac="aa:bb:cc:dd:ee:ff", brand="auto")
            self.assertIn("$his$", cid_auto)
            self.assertTrue(user_auto.startswith("his$"))

    def test_creds_invalid_brand_or_mac_case_raises(self):
        with self.assertRaises(ValueError):
            pair.creds("modern", mac="AA:BB:CC:DD:EE:FF", brand="bad$brand")
        with self.assertRaises(ValueError):
            pair.creds("modern", mac="AA:BB:CC:DD:EE:FF", mac_case="mixed")

    def test_mac_case_formatting(self):
        self.assertEqual(pair.format_colon_mac("a1b2c3d4e5f6"), "A1:B2:C3:D4:E5:F6")
        self.assertEqual(pair.format_colon_mac("a1b2c3d4e5f6", mac_case="upper"), "A1:B2:C3:D4:E5:F6")
        self.assertEqual(pair.format_colon_mac("A1B2C3D4E5F6", mac_case="lower"), "a1:b2:c3:d4:e5:f6")
        self.assertEqual(pair.format_colon_mac("A1-B2-C3-D4-E5-F6", mac_case="lower"), "a1:b2:c3:d4:e5:f6")
        self.assertEqual(pair.format_colon_mac("a1:b2:c3:d4:e5:f6", mac_case="auto"), "A1:B2:C3:D4:E5:F6")
        self.assertEqual(pair.format_colon_mac("not-a-mac", mac_case="lower"), "not-a-mac")

        with patch.object(pair.time, "time", return_value=FIXED_TS):
            cid_low, user_low, _ = pair.creds("modern", mac="AA:BB:CC:DD:EE:FF", brand="wel", mac_case="lower")
            expected_digest = hashlib.md5(f"{pair.CLIENT_ID_PATTERN}$aa:bb:cc:dd:ee:ff".encode()).hexdigest().upper()
            self.assertEqual(cid_low, f"aa:bb:cc:dd:ee:ff$wel${expected_digest[:6]}_vidaacommon_001")
            self.assertEqual(user_low, f"wel${FIXED_TS ^ pair.XOR_MASK}")

            cid_up, _, _ = pair.creds("modern", mac="aa:bb:cc:dd:ee:ff", brand="his", mac_case="upper")
            expected_up = hashlib.md5(f"{pair.CLIENT_ID_PATTERN}$AA:BB:CC:DD:EE:FF".encode()).hexdigest().upper()
            self.assertEqual(cid_up, f"AA:BB:CC:DD:EE:FF$his${expected_up[:6]}_vidaacommon_001")

    def test_xml_brand_parser(self):
        tos_xml = """<root><device><modelDescription>
            transport_protocol=3290
            region=8
            brand=tos
            vidaa_support=1
        </modelDescription></device></root>"""
        wel_xml = "<root><device><modelDescription>platform=1 brand=WEL vidaa_support=1</modelDescription></device></root>"
        stub_xml = "<root><device><friendlyName>TV</friendlyName><modelName>55E7QE</modelName></device></root>"

        self.assertEqual(pair.find_brand_in_xml(tos_xml), "tos")
        self.assertEqual(pair.parse_brand_from_xml(tos_xml), "tos")
        self.assertEqual(pair.find_brand_in_xml(wel_xml), "wel")
        self.assertEqual(pair.parse_brand_from_xml(wel_xml), "wel")
        self.assertIsNone(pair.find_brand_in_xml(stub_xml))
        self.assertEqual(pair.parse_brand_from_xml(stub_xml), "his")
        self.assertEqual(pair.parse_brand_from_xml(""), "his")
        self.assertEqual(pair.parse_brand_from_xml(None), "his")

    def test_detect_brand_skips_stub_and_falls_back(self):
        stub_xml = "<root><device><modelName>50C450ME</modelName></device></root>"
        tos_xml = "<root><device><modelDescription>transport_protocol=3290 brand=tos</modelDescription></device></root>"

        def fake_fetch(url, timeout=2.0):
            if ":18400/" in url:
                return tos_xml
            if ":3366/" in url:
                return stub_xml
            return None

        with patch.object(pair, "_fetch_url_text", side_effect=fake_fetch), \
                patch.object(pair, "_ssdp_locations_for_host", return_value=[]):
            self.assertEqual(pair.detect_brand("192.0.2.10"), "tos")

        # Only stub descriptors -> SSDP discovery fallback -> still found
        with patch.object(pair, "_fetch_url_text", side_effect=lambda url, timeout=2.0: (
                tos_xml if ":49152/" in url else stub_xml)), \
                patch.object(pair, "_ssdp_locations_for_host", return_value=["http://192.0.2.10:49152/desc.xml"]):
            self.assertEqual(pair.detect_brand("192.0.2.10"), "tos")

        # Nothing carries brand= -> default 'his'
        with patch.object(pair, "_fetch_url_text", return_value=stub_xml), \
                patch.object(pair, "_ssdp_locations_for_host", return_value=[]):
            self.assertEqual(pair.detect_brand("192.0.2.10"), "his")

    def test_parse_args_preserves_legacy_positionals_and_flags(self):
        args = pair.parse_args(["192.0.2.5"])
        self.assertEqual(args.host, "192.0.2.5")
        self.assertIsNone(args.pin)
        self.assertIsNone(args.brand)
        self.assertIsNone(args.mac_case)

        args2 = pair.parse_args(["192.0.2.5", "1234", "--brand", "wel", "--mac-case", "lower"])
        self.assertEqual(args2.host, "192.0.2.5")
        self.assertEqual(args2.pin, "1234")
        self.assertEqual(args2.brand, "wel")
        self.assertEqual(args2.mac_case, "lower")

    def test_vidaa_server_session_brand_loading_and_fallback(self):
        self.assertEqual(vidaa_server.session_brand(None), "his")
        self.assertEqual(vidaa_server.session_brand({}), "his")
        self.assertEqual(vidaa_server.session_brand({"brand": "tos", "_client_id": "AA:BB$tos$123456_vidaacommon_001"}), "tos")
        self.assertEqual(vidaa_server.session_brand({"_brand": "WEL"}), "wel")
        # Legacy tokens.json without explicit brand field falls back to client_id segment, then 'his'
        self.assertEqual(
            vidaa_server.session_brand({"_client_id": "AA:BB:CC:DD:EE:FF$tve$123456_vidaacommon_001"}),
            "tve",
        )
        self.assertEqual(
            vidaa_server.session_brand({"_client_id": "AA:BB:CC:DD:EE:FF$his$123456_vidaacommon_001"}),
            "his",
        )
        self.assertEqual(vidaa_server.session_brand({"_client_id": "VIDAALAUNCHER$normal"}), "his")

        with tempfile.TemporaryDirectory() as td:
            tokens_path = os.path.join(td, "tokens.json")
            with open(tokens_path, "w", encoding="utf-8") as fh:
                json.dump({
                    "_profile": "modern",
                    "_username": "wel$12345",
                    "_client_id": "aa:bb:cc:dd:ee:ff$wel$ABCDEF_vidaacommon_001",
                    "accesstoken": "tok",
                    "brand": "wel",
                }, fh)
            mock_client = MagicMock()
            with patch.object(vidaa_server, "TOKENS_FILE", tokens_path), \
                    patch.object(vidaa_server, "tls_context", return_value=None), \
                    patch.object(vidaa_server.mqtt, "Client", return_value=mock_client):
                bridge = vidaa_server.TVBridge("192.0.2.10")
            self.assertEqual(bridge.brand, "wel")
            self.assertEqual(bridge.device, "aa:bb:cc:dd:ee:ff$wel$ABCDEF_vidaacommon_001")
            self.assertEqual(bridge.username, "wel$12345")
            self.assertIn("brand=wel", bridge._identity())


if __name__ == "__main__":
    unittest.main()
