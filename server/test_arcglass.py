import unittest
from unittest.mock import Mock

from server.vidaa_server import TVBridge


class ArcGlassBridgeTests(unittest.TestCase):
    def setUp(self):
        self.bridge = object.__new__(TVBridge)
        self.bridge.apps_list = Mock(return_value=[
            {"appId": 8, "name": "Player", "url": "first"},
            {"appId": "2", "name": "Player", "url": "second",
             "httpIcon": "https://example.invalid/cover.png"},
            {"name": "Missing ID"},
        ])
        self.bridge.call = Mock()

    def test_home_keeps_tv_order_and_only_exposes_display_fields(self):
        self.assertEqual(self.bridge.home_apps(), [
            {"appId": "8", "name": "Player", "hasThumbnail": False},
            {"appId": "2", "name": "Player", "hasThumbnail": True},
        ])

    def test_launch_uses_exact_id_even_if_names_match(self):
        self.assertTrue(self.bridge.launch_by_id("2")["ok"])
        self.bridge.call.assert_called_once_with("ui_service", "launchapp",
                                                {"appId": "2", "name": "Player", "url": "second"})

    def test_stale_or_empty_id_never_opens_another_app(self):
        for app_id in ("", "missing"):
            self.assertFalse(self.bridge.launch_by_id(app_id)["ok"])
        self.bridge.call.assert_not_called()
