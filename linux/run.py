#!/usr/bin/env python3
"""Run LARP with a private PipeWire sink and the Spotify MPRIS bridge."""
import argparse
import fcntl
import json
import logging
import os
from pathlib import Path
import shutil
import signal
import subprocess
import tempfile
import time

import dbus

SPOTIFY = "org.mpris.MediaPlayer2.spotify"
OBJECT = "/org/mpris/MediaPlayer2"
PLAYER = "org.mpris.MediaPlayer2.Player"
SINK_DESCRIPTION = "LarpSpotifyRadio"
SINK_NAME = "larp_spotify_radio"
NO_OWNER = "org.freedesktop.DBus.Error.NameHasNoOwner"


def pactl(*args):
    return subprocess.check_output(["pactl", *args], text=True, timeout=3).strip()


def pipewire_clients():
    graph = json.loads(subprocess.check_output(["pw-dump"], text=True, timeout=3))
    return {str(item["id"]): item["info"].get("props", {}) for item in graph
            if item["type"] == "PipeWire:Interface:Client" and item.get("info")}


def is_spotify(stream, clients):
    props = stream["properties"]
    # Native PipeWire streams can identify Spotify only on the owning client.
    props = {**clients.get(str(props.get("client.id")), {}), **props}
    return (props.get("application.process.binary") == "spotify"
            or props.get("application.id") in {"com.spotify.Client", "spotify"})


def stream_identity(stream):
    return (stream["index"], stream["client"], stream["properties"].get("application.process.id"))


class AudioRoute:
    def __init__(self):
        self.module = None
        self.sink = None
        self.original = {}
        self.clients = {}

    @staticmethod
    def streams():
        return json.loads(pactl("--format=json", "list", "sink-inputs"))

    def start(self):
        sinks = json.loads(pactl("--format=json", "list", "sinks"))
        if any(sink["name"] == SINK_NAME for sink in sinks):
            raise RuntimeError(f"The {SINK_NAME} output already exists. Remove the stale output before starting LARP.")
        self.module = pactl("load-module", "module-null-sink", f"sink_name={SINK_NAME}",
                            f"sink_properties=device.description={SINK_DESCRIPTION}", "rate=44100", "channels=2")
        sinks = json.loads(pactl("--format=json", "list", "sinks"))
        self.sink = next(sink["index"] for sink in sinks if sink["name"] == SINK_NAME)
        self.refresh()

    def refresh(self):
        streams = self.streams()
        active_clients = {
            str(stream["properties"]["client.id"]) for stream in streams
            if stream["properties"].get("client.id") is not None
            and not stream["properties"].get("application.process.binary")
        }
        self.clients = {key: props for key, props in self.clients.items() if key in active_clients}
        if active_clients.difference(self.clients):
            self.clients.update((key, props) for key, props in pipewire_clients().items()
                                if key in active_clients)
        for stream in streams:
            if stream["sink"] == self.sink:
                if not is_spotify(stream, self.clients):
                    raise RuntimeError("Another application is using the Spotify Radio sink.")
                continue
            if is_spotify(stream, self.clients):
                pactl("move-sink-input", str(stream["index"]), SINK_NAME)
                self.original[stream_identity(stream)] = stream["sink"]

    def close(self):
        if self.module is None:
            return
        try:
            for stream in self.streams():
                previous = self.original.get(stream_identity(stream))
                if stream["sink"] == self.sink and previous is not None:
                    try:
                        pactl("move-sink-input", str(stream["index"]), str(previous))
                    except (subprocess.SubprocessError, OSError):
                        pass  # Unloading the sink also removes its routes.
        finally:
            pactl("unload-module", self.module)
            self.module = None


def track_text(value):
    return str(value).replace("\0", "").encode()[:191].decode("utf-8", "ignore").encode()


class Desktop:
    def __init__(self, directory, bus):
        self.directory = directory
        self.bus = bus
        self.owner = None
        self.in_menu = False
        self.paused_track = None
        self.seen_paused = False
        self.metadata = None

    def spotify(self):
        try:
            owner = self.bus.get_name_owner(SPOTIFY)
            proxy = self.bus.get_object(owner, OBJECT, introspect=False)
            session = dbus.Interface(proxy, PLAYER)
            state = dbus.Interface(proxy, "org.freedesktop.DBus.Properties").GetAll(PLAYER, timeout=1)
            return owner, session, state
        except dbus.DBusException as error:
            if error.get_dbus_name() not in {NO_OWNER, "org.freedesktop.DBus.Error.ServiceUnknown"}:
                raise
            return None, None, {}

    def refresh(self, game_state):
        owner, session, state = self.spotify()
        if owner != self.owner:
            self.paused_track = None
        self.owner = owner
        track = state.get("Metadata", {})
        metadata = track_text(track.get("xesam:title", "")) + b"\0" + track_text(
            ", ".join(track.get("xesam:artist", ())))
        if metadata != self.metadata:
            temporary = self.directory / "metadata.tmp"
            temporary.write_bytes(metadata)
            temporary.replace(self.directory / "metadata")
            self.metadata = metadata

        entered = game_state == "2" and not self.in_menu
        if game_state in {"1", "2"}:
            self.in_menu = game_state == "2"
        track_id = track.get("mpris:trackid")
        playback = state.get("PlaybackStatus")
        if self.paused_track is not None:
            if track_id != self.paused_track or playback == "Stopped":
                self.paused_track = None
            elif playback == "Paused":
                self.seen_paused = True
                if game_state == "1":
                    self.paused_track = None
                    session.Play(timeout=1)
            elif self.seen_paused or game_state == "1":
                self.paused_track = None
        elif entered and track_id and playback == "Playing" and state.get("CanPause"):
            session.Pause(timeout=1)
            self.paused_track = track_id
            self.seen_paused = False

    def close(self):
        if self.paused_track is not None:
            self.refresh("1")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", nargs=argparse.REMAINDER, help="LARP launcher followed by its arguments")
    args = parser.parse_args()
    if not args.command:
        parser.error("provide the LARP launcher")
    for tool in ("pactl", "pw-dump"):
        if shutil.which(tool) is None:
            parser.error(f"{tool} is required for PipeWire audio routing")
    runtime_dir = os.environ.get("XDG_RUNTIME_DIR")
    if not runtime_dir or not Path(runtime_dir).is_dir():
        parser.error("run this launcher from your Linux desktop session (XDG_RUNTIME_DIR is unavailable)")
    runtime = Path(runtime_dir)
    with (runtime / "larp-spotify-radio.lock").open("w") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            parser.error("Spotify Radio is already running")
        with tempfile.TemporaryDirectory(prefix="larp-spotify-", dir=runtime) as private:
            directory = Path(private)
            desktop = Desktop(directory, dbus.SessionBus())
            route = AudioRoute()
            try:
                route.start()
                env = dict(os.environ, SPOTIFY_RADIO_LINUX_DIR="Z:" + private.replace("/", "\\"),
                           SPOTIFY_RADIO_LINUX_SINK=SINK_DESCRIPTION)
                mounts = env.get("PRESSURE_VESSEL_FILESYSTEMS_RW", "")
                env["PRESSURE_VESSEL_FILESYSTEMS_RW"] = f"{mounts}:{private}" if mounts else private
                with subprocess.Popen(args.command, env=env) as game:
                    try:
                        next_route = 0
                        route_error = desktop_error = None
                        pause = directory / "pause"
                        while game.poll() is None:
                            now = time.monotonic()
                            if route.module is not None and now >= next_route:
                                try:
                                    route.refresh()
                                    route_error = None
                                except RuntimeError as error:
                                    # Never leave a stream from another application in the radio.
                                    logging.warning("%s Disabling radio audio.", error)
                                    route.close()
                                except (subprocess.SubprocessError, OSError, ValueError) as error:
                                    if str(error) != route_error:
                                        logging.warning("Could not check the Spotify audio route: %s", error)
                                        route_error = str(error)
                                next_route = now + 1
                            try:
                                desktop.refresh(pause.read_text() if pause.exists() else "0")
                                desktop_error = None
                            except dbus.DBusException as error:
                                if str(error) != desktop_error:
                                    logging.warning("Could not reach Spotify over MPRIS: %s", error)
                                    desktop_error = str(error)
                            time.sleep(0.2)
                    except BaseException:
                        if game.poll() is None:
                            game.terminate()
                        raise
                    return game.returncode
            finally:
                try:
                    desktop.close()
                except dbus.DBusException as error:
                    logging.warning("Could not release Spotify pause: %s", error)
                finally:
                    route.close()


if __name__ == "__main__":
    def stop(_number, _frame):
        raise KeyboardInterrupt

    signal.signal(signal.SIGTERM, stop)
    try:
        raise SystemExit(main())
    except KeyboardInterrupt:
        raise SystemExit(130)
    except (RuntimeError, OSError, subprocess.SubprocessError, dbus.DBusException) as error:
        logging.error("%s", error)
        raise SystemExit(1)
