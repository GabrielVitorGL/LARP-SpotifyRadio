from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from run import AudioRoute, Desktop, is_spotify, track_text


class Player:
    def __init__(self):
        self.state = {
            "Metadata": {"mpris:trackid": "/test/track", "xesam:title": "Canção",
                         "xesam:artist": ["Ana", "João"]},
            "PlaybackStatus": "Playing",
            "CanPause": True,
        }
        self.calls = []

    def Pause(self, timeout):
        self.calls.append("pause")
        self.state["PlaybackStatus"] = "Paused"

    def Play(self, timeout):
        self.calls.append("play")
        self.state["PlaybackStatus"] = "Playing"


class DesktopTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.directory = Path(temporary.name)
        self.player = Player()
        self.desktop = Desktop(self.directory, None)
        self.desktop.spotify = lambda: (":1.1", self.player, self.player.state)

    def test_metadata_and_menu_round_trip(self):
        self.desktop.refresh("1")
        self.assertEqual((self.directory / "metadata").read_bytes(), "Canção\0Ana, João".encode())
        for state in ("2", "2", "0", "2", "1", "1"):
            self.desktop.refresh(state)
        self.assertEqual(self.player.calls, ["pause", "play"])

    def test_manually_paused_track_stays_paused(self):
        self.player.state["PlaybackStatus"] = "Paused"
        self.desktop.refresh("2")
        self.desktop.refresh("1")
        self.assertEqual(self.player.calls, [])

    def test_changed_track_is_not_resumed(self):
        self.desktop.refresh("2")
        self.player.state["Metadata"]["mpris:trackid"] = "/test/another"
        self.desktop.refresh("1")
        self.assertEqual(self.player.calls, ["pause"])

    def test_playback_resumed_manually_is_not_restarted(self):
        self.desktop.refresh("2")
        self.desktop.refresh("2")
        self.player.state["PlaybackStatus"] = "Playing"
        self.desktop.refresh("2")
        self.player.state["PlaybackStatus"] = "Paused"
        self.desktop.refresh("1")
        self.assertEqual(self.player.calls, ["pause"])

    def test_closing_game_releases_owned_pause(self):
        self.desktop.refresh("2")
        self.desktop.close()
        self.assertEqual(self.player.calls, ["pause", "play"])

    def test_truncates_utf8_at_character_boundary(self):
        self.assertEqual(track_text("á" * 110 + "\0").decode(), "á" * 95)


class SpotifyStreamTests(unittest.TestCase):
    def test_uses_native_pipewire_client_identity(self):
        stream = {"properties": {"client.id": "42", "media.role": "music"}}
        self.assertTrue(is_spotify(stream, {"42": {"application.process.binary": "spotify"}}))
        self.assertFalse(is_spotify(stream, {"42": {"application.process.binary": "firefox"}}))

    def test_accepts_pulse_spotify_stream(self):
        stream = {"properties": {"application.id": "com.spotify.Client"}}
        self.assertTrue(is_spotify(stream, {}))


class AudioRouteTests(unittest.TestCase):
    def test_reuses_native_client_lookup_until_stream_disappears(self):
        route = AudioRoute()
        route.sink = 100
        stream = {"index": 42, "client": "1", "sink": 3, "properties": {"client.id": "12"}}
        routed = {**stream, "sink": 100}
        with patch.object(route, "streams", side_effect=[[stream], [routed], [], [stream]]), \
             patch("run.pipewire_clients", return_value={"12": {"application.process.binary": "spotify"}}) as clients, \
             patch("run.pactl") as pactl:
            route.refresh()
            route.refresh()
            clients.assert_called_once()
            route.refresh()
            route.refresh()
            self.assertEqual(clients.call_count, 2)
            self.assertEqual(pactl.call_count, 2)

    def test_leaves_another_players_stream_on_its_original_output(self):
        route = AudioRoute()
        route.sink = 100
        stream = {"index": 42, "client": "1", "sink": 3,
                  "properties": {"application.process.binary": "firefox"}}
        with patch.object(route, "streams", return_value=[stream]), patch("run.pactl") as pactl:
            route.refresh()
            pactl.assert_not_called()
