#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs) - StudioKEYS changes and the VST3 companion
"""Headless run of the Ableton Live remote script (plugin/ableton/StudioKEYS).

Loads the package with stub `Live` and `_Framework` modules (they only exist inside Ableton),
instantiates StudioKEYS(ControlSurface), and checks the map it builds and the SysEx it sends
against firmware/src/sk_live.c:
  - control surface ports ("StudioKEYS Live")
  - button / encoder / fader MIDI numbers (notes 36..86, CCs 21..28, 41..44)
  - bank-button order the _Framework expects: scene (down, up), track (right, left)
  - face / pad-face / keys toggles: the elements rebound and the state SysEx pushed
  - state + name SysEx bytes, parsed the way sk_live_sysex() reads them
  - transport + capture MIDI + song listeners
"""
import contextlib
import importlib.util
import sys
import types
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCR = ROOT / "plugin" / "ableton" / "StudioKEYS"

fail = 0


def check(name, ok):
    global fail
    print(f"  {name:<70} {'ok' if ok else 'FAIL'}")
    fail += not ok


# ---- _Framework / Live stubs --------------------------------------------------------------

class Element:
    def __init__(self, *a):
        self.args = a
        self.listeners = []
        self.sent_values = []

    def add_value_listener(self, fn):
        if fn not in self.listeners:
            self.listeners.append(fn)

    def remove_value_listener(self, fn):
        self.listeners.remove(fn)

    def value_has_listener(self, fn):
        return fn in self.listeners

    def send_value(self, value, force=False):
        self.sent_values.append((value, force))


class ButtonElement(Element):
    pass


class EncoderElement(Element):
    pass


class SliderElement(Element):
    pass


class ButtonMatrixElement:
    def __init__(self, rows=None):
        self.rows = rows


class Component:
    def __init__(self, *a):
        self.calls = []

    def __getattr__(self, name):
        raise AttributeError(name)


class SessionComponent:
    def __init__(self, tracks, scenes):
        self.tracks, self.scenes = tracks, scenes
        self.offset = 0
        self.offset_listeners = []
        self.scene_bank = None
        self.track_bank = None
        self.clip_launch = "unset"
        self.stop_all = None
        self.mixer = None

    def name_set(self, n): pass

    def set_scene_bank_buttons(self, a, b): self.scene_bank = (a, b)
    def set_track_bank_buttons(self, a, b): self.track_bank = (a, b)
    def set_mixer(self, m): self.mixer = m
    def set_stop_all_clips_button(self, b): self.stop_all = b
    def set_clip_launch_buttons(self, m): self.clip_launch = m
    def track_offset(self): return self.offset
    def add_offset_listener(self, fn): self.offset_listeners.append(fn)
    def remove_offset_listener(self, fn): self.offset_listeners.remove(fn)
    def offset_has_listener(self, fn): return fn in self.offset_listeners


class Strip:
    def __init__(self):
        self.calls = {}

    def __getattr__(self, name):
        def setter(*a):
            self.calls[name] = a
        return setter


class MixerComponent:
    def __init__(self, n):
        self.strips = [Strip() for _ in range(n)]

    def channel_strip(self, i):
        return self.strips[i]


class TransportComponent:
    def __init__(self):
        self.calls = {}

    def __getattr__(self, name):
        def setter(*a):
            self.calls[name] = a
        return setter


class DeviceComponent:
    def __init__(self):
        self.calls = {}

    def __getattr__(self, name):
        def setter(*a):
            self.calls[name] = a
        return setter


class DrumGroupComponent:
    def __init__(self):
        self.calls = {}

    def __getattr__(self, name):
        def setter(*a):
            self.calls[name] = a
        return setter


class ControlSurface:
    def __init__(self, c_instance):
        self.c_instance = c_instance
        self.sent = c_instance.sent
        self.held = c_instance.held
        self.super_disconnected = False

    def component_guard(self): return contextlib.nullcontext()
    def song(self): return self.c_instance.song
    def _send_midi(self, msg): self.sent.append(tuple(msg))
    def show_message(self, s): self.c_instance.messages.append(s)
    def set_highlighting_session_component(self, c): self.highlight = c
    def set_device_component(self, c): self.device_component = c
    def disconnect(self): self.super_disconnected = True


class Track:
    def __init__(self, name, devices=None):
        self.name = name
        self.devices = list(devices) if devices is not None else []
        self.name_listeners = []

    def add_name_listener(self, fn):
        if fn not in self.name_listeners:
            self.name_listeners.append(fn)

    def remove_name_listener(self, fn):
        self.name_listeners.remove(fn)

    def name_has_listener(self, fn):
        return fn in self.name_listeners


class Song:
    def __init__(self, tracks):
        self.tracks = tracks
        self.is_playing = False
        self.record_mode = False
        self.session_record = False
        self.metronome = False
        self.listeners = {"play": [], "rec": [], "session_rec": [], "metro": []}
        self.appointed_device = None
        self.appointed_device_listeners = []
        self.track_listeners = []
        self.visible_tracks_listeners = []
        self.view = types.SimpleNamespace(
            selected_track=tracks[0] if tracks else None,
            add_selected_track_listener=lambda fn: self.track_listeners.append(fn),
            remove_selected_track_listener=lambda fn: self.track_listeners.remove(fn),
            selected_track_has_listener=lambda fn: fn in self.track_listeners)
        self.captured = 0

    @property
    def visible_tracks(self):
        return self.tracks

    def add_is_playing_listener(self, fn): self.listeners["play"].append(fn)
    def remove_is_playing_listener(self, fn): self.listeners["play"].remove(fn)
    def is_playing_has_listener(self, fn): return fn in self.listeners["play"]
    def add_record_mode_listener(self, fn): self.listeners["rec"].append(fn)
    def remove_record_mode_listener(self, fn): self.listeners["rec"].remove(fn)
    def record_mode_has_listener(self, fn): return fn in self.listeners["rec"]
    def add_session_record_listener(self, fn): self.listeners["session_rec"].append(fn)
    def remove_session_record_listener(self, fn): self.listeners["session_rec"].remove(fn)
    def session_record_has_listener(self, fn): return fn in self.listeners["session_rec"]
    def add_metronome_listener(self, fn): self.listeners["metro"].append(fn)
    def remove_metronome_listener(self, fn): self.listeners["metro"].remove(fn)
    def metronome_has_listener(self, fn): return fn in self.listeners["metro"]
    def add_visible_tracks_listener(self, fn): self.visible_tracks_listeners.append(fn)
    def remove_visible_tracks_listener(self, fn): self.visible_tracks_listeners.remove(fn)
    def visible_tracks_has_listener(self, fn): return fn in self.visible_tracks_listeners
    def add_appointed_device_listener(self, fn): self.appointed_device_listeners.append(fn)
    def remove_appointed_device_listener(self, fn): self.appointed_device_listeners.remove(fn)
    def appointed_device_has_listener(self, fn): return fn in self.appointed_device_listeners
    def capture_midi(self): self.captured += 1


def install_fakes():
    def mod(name, **attrs):
        m = types.ModuleType(name)
        for k, v in attrs.items():
            setattr(m, k, v)
        sys.modules[name] = m
        return m

    mod("Live", MidiMap=types.SimpleNamespace(
        MapMode=types.SimpleNamespace(relative_smooth_binary_offset=0)))
    fw = mod("_Framework")
    mod("_Framework.ControlSurface", ControlSurface=ControlSurface)
    mod("_Framework.ButtonElement", ButtonElement=ButtonElement)
    mod("_Framework.EncoderElement", EncoderElement=EncoderElement)
    mod("_Framework.SliderElement", SliderElement=SliderElement)
    mod("_Framework.InputControlElement", MIDI_NOTE_TYPE=1, MIDI_CC_TYPE=0)
    mod("_Framework.SessionComponent", SessionComponent=SessionComponent)
    mod("_Framework.MixerComponent", MixerComponent=MixerComponent)
    mod("_Framework.TransportComponent", TransportComponent=TransportComponent)
    mod("_Framework.DeviceComponent", DeviceComponent=DeviceComponent)
    mod("_Framework.DrumGroupComponent", DrumGroupComponent=DrumGroupComponent)
    mod("_Framework.ButtonMatrixElement", ButtonMatrixElement=ButtonMatrixElement)
    return fw


def load_package():
    # Load the package as "StudioKEYS" so its relative imports (from . import midi) resolve.
    init = SCR / "__init__.py"
    spec = importlib.util.spec_from_file_location(
        "StudioKEYS", str(init), submodule_search_locations=[str(SCR)])
    pkg = importlib.util.module_from_spec(spec)
    sys.modules["StudioKEYS"] = pkg
    spec.loader.exec_module(pkg)
    return pkg


class Instance:
    def __init__(self):
        dev = types.SimpleNamespace(name="Operator", can_have_drum_pads=False, parameters=[])
        tracks = [Track(f"Trk {i+1}", [dev] if i == 0 else []) for i in range(6)]
        self.song = Song(tracks)
        self.sent = []
        self.messages = []
        self.held = {}


def last_sysex(sent, cmd):
    for m in reversed(sent):
        if len(m) >= 7 and m[0] == 0xF0 and m[5] == cmd:
            return m
    return None


def main():
    install_fakes()
    pkg = load_package()
    from StudioKEYS import midi as M
    inst = Instance()
    cs = pkg.create_instance(inst)

    check("suggested ports are StudioKEYS Live",
          cs._suggested_input_port == "StudioKEYS Live" and cs._suggested_output_port == "StudioKEYS Live")
    check("initial state SysEx pushed: session, clips, bank 0, keys->synth, stopped",
          last_sysex(inst.sent, 0x01) == (0xF0, 0x7D, 0x53, 0x4B, 0x4D, 0x01, 0, 0, 0, 0, 0, 0, 0, 0xF7))
    names = [m for m in inst.sent if len(m) == 16 and m[5] == 0x02]
    check("4 strip names pushed (SysEx 02, indices 0..3, 8 chars each)",
          [m[6] for m in names] == [0, 1, 2, 3] and
          b"".join(bytes(m[7:15]) for m in names) == b"Trk 1   Trk 2   Trk 3   Trk 4   ")

    # ---- the MIDI map the surface builds ----
    check("clip matrix = 2 scenes x 4 tracks of pads 36..43",
          [e.args[3] for row in cs._clip_matrix.rows for e in row] == list(range(36, 44)))
    check("drum matrix = 8 pads 36..43", [e.args[3] for e in cs._drum_matrix.rows[0]] == list(range(36, 44)))
    check("transport buttons: play 80, stop 81, session rec 82, metro 83",
          (cs._transport.calls["set_play_button"][0].args[3],
           cs._transport.calls["set_stop_button"][0].args[3],
           cs._rec_btn.args[3],
           cs._transport.calls["set_metronome_button"][0].args[3]) == (80, 81, 82, 83) and
          "set_record_button" not in cs._transport.calls)
    check("volume controls = faders CC 41..44 (absolute)",
          [s.calls["set_volume_control"][0].args[2] for s in cs._mixer.strips] == [41, 42, 43, 44])
    check("mute/solo/arm/sel buttons = notes 48/52/56/60..",
          ([s.calls["set_mute_button"][0].args[3] for s in cs._mixer.strips],
           [s.calls["set_solo_button"][0].args[3] for s in cs._mixer.strips],
           [s.calls["set_arm_button"][0].args[3] for s in cs._mixer.strips],
           [s.calls["set_select_button"][0].args[3] for s in cs._mixer.strips]) ==
          ([48, 49, 50, 51], [52, 53, 54, 55], [56, 57, 58, 59], [60, 61, 62, 63]))
    check("stop-all-clips button = note 44", cs._session.stop_all.args[3] == 44)
    check("scene bank (down, up) = (SCENE_P 86, SCENE_M 85)",
          (cs._session.scene_bank[0].args[3], cs._session.scene_bank[1].args[3]) == (86, 85))
    check("track bank (right, left) = (BANK_P 47, BANK_M 46)",
          (cs._session.track_bank[0].args[3], cs._session.track_bank[1].args[3]) == (47, 46))
    check("session is linked to the mixer so the bank buttons move the strips",
          cs._session.mixer is cs._mixer)
    check("Session face: the device component is bound to the selected track's first device",
          cs._device.calls.get("set_device", (None,))[0] is inst.song.tracks[0].devices[0])
    check("initial face: device macros bound (8 encoders CC 21..28), pads = clips",
          cs._device.calls["set_parameter_controls"][0] == tuple(cs._macros) and
          cs._session.clip_launch is cs._clip_matrix and cs._drums.calls.get("set_matrix") == (None,))
    check("macros are relative encoders on CC 21..28",
          [e.args[2] for e in cs._macros] == list(range(21, 29)))

    # ---- selecting another track rebinds the device component ----
    dev2 = types.SimpleNamespace(name="EQ Eight", can_have_drum_pads=False, parameters=[])
    inst.song.tracks[1].devices.append(dev2)
    inst.song.view.selected_track = inst.song.tracks[1]
    for fn in inst.song.track_listeners:
        fn()
    check("selecting a track rebinds the device component to its first device",
          cs._device.calls["set_device"][0] is dev2)
    inst.song.view.selected_track = inst.song.tracks[0]
    for fn in inst.song.track_listeners:
        fn()

    # ---- appointed_device (blue hand) takes precedence over track device[0] ----
    dev_blue = types.SimpleNamespace(name="Wavetable", can_have_drum_pads=False, parameters=[])
    inst.song.appointed_device = dev_blue
    for fn in list(inst.song.appointed_device_listeners):
        fn()
    check("appointed_device listener binds device component to blue-hand device",
          cs._device.calls["set_device"][0] is dev_blue)
    inst.song.view.selected_track = inst.song.tracks[1]
    for fn in list(inst.song.track_listeners):
        fn()
    check("selected_track change keeps blue-hand device when appointed",
          cs._device.calls["set_device"][0] is dev_blue)
    inst.song.appointed_device = None
    for fn in list(inst.song.appointed_device_listeners):
        fn()
    check("clearing appointed_device falls back to selected track's first device",
          cs._device.calls["set_device"][0] is dev2)
    inst.song.view.selected_track = inst.song.tracks[0]
    for fn in list(inst.song.track_listeners):
        fn()

    # ---- face toggle (PARA, note 70) ----
    inst.sent.clear()
    cs._face_btn.listeners[0](1)
    cs._face_btn.listeners[0](0)   # release: must not toggle back
    check("PARA: face -> Mixer, pan on CC 21..24 + send on 25..28, macros unbound",
          cs._face == 1 and cs._mixer.strips[0].calls["set_pan_control"][0] is cs._pans[0] and
          cs._mixer.strips[0].calls["set_send_controls"] == ((cs._sends[0],),) and
          cs._device.calls["set_parameter_controls"] == (None,))
    check("PARA: state SysEx now has face=1", last_sysex(inst.sent, 0x01)[6] == 1)
    cs._face_btn.listeners[0](1)
    check("PARA again: back to Session, macros rebound",
          cs._face == 0 and cs._device.calls["set_parameter_controls"][0] == tuple(cs._macros))

    # ---- pad face toggle (SCALE, note 71) ----
    drum_rack = types.SimpleNamespace(name="Drum Rack", can_have_drum_pads=True, parameters=[])
    inst.song.tracks[2].devices.append(drum_rack)
    cs._drums.calls.pop("set_drum_group_device", None)
    inst.song.view.selected_track = inst.song.tracks[2]
    for fn in list(inst.song.track_listeners):
        fn()
    check("CLIPS face: selecting track with drum rack does not rebind drums",
          "set_drum_group_device" not in cs._drums.calls)
    inst.song.view.selected_track = inst.song.tracks[0]
    for fn in list(inst.song.track_listeners):
        fn()

    cs._padface_btn.listeners[0](1)
    check("SCALE: drums matrix bound, clip launch released, state pad_face=1",
          cs._session.clip_launch is None and cs._drums.calls["set_matrix"][0] is cs._drum_matrix and
          last_sysex(inst.sent, 0x01)[7] == 1)
    inst.song.view.selected_track = inst.song.tracks[2]
    for fn in list(inst.song.track_listeners):
        fn()
    check("DRUM face: selecting track with drum rack rebinds DrumGroupComponent",
          cs._drums.calls["set_drum_group_device"][0] is drum_rack)
    inst.song.view.selected_track = inst.song.tracks[0]
    for fn in list(inst.song.track_listeners):
        fn()
    check("DRUM face: selecting track without drum rack clears DrumGroupComponent",
          cs._drums.calls["set_drum_group_device"][0] is None)
    cs._padface_btn.listeners[0](1)
    check("SCALE again: clips rebound, pad_face=0",
          cs._session.clip_launch is cs._clip_matrix and last_sysex(inst.sent, 0x01)[7] == 0)

    # ---- keys routing (GLOBE, note 72) ----
    cs._keys_btn.listeners[0](1)
    st = last_sysex(inst.sent, 0x01)
    check("GLOBE: keys bit set in state (d[9] = 1)", st[9] == 1 and cs._keys_to_daw is True)
    check("GLOBE: message shown 'KEYS -> LIVE'", inst.messages[-1] == "KEYS -> LIVE")
    cs._keys_btn.listeners[0](1)
    check("GLOBE again: keys bit clear", last_sysex(inst.sent, 0x01)[9] == 0)

    # ---- capture MIDI (note 84) ----
    cs._capture_btn.listeners[0](1)
    check("CAPTURE: song.capture_midi() called once", inst.song.captured == 1)

    # ---- song listeners push state ----
    inst.sent.clear()
    inst.song.is_playing = True
    for fn in inst.song.listeners["play"]:
        fn()
    check("is_playing listener pushes playing=1", last_sysex(inst.sent, 0x01)[10] == 1)
    inst.song.session_record = True
    for fn in inst.song.listeners["session_rec"]:
        fn()
    check("session_record listener pushes recording=1 and lights REC LED",
          last_sysex(inst.sent, 0x01)[11] == 1 and cs._rec_btn.sent_values[-1] == (127, True))
    cs._rec_btn.listeners[0](1)
    cs._rec_btn.listeners[0](0)   # release: must not toggle back
    check("REC button (note 82) toggles session_record off and clears LED/state",
          inst.song.session_record is False and inst.song.record_mode is False and
          last_sysex(inst.sent, 0x01)[11] == 0 and cs._rec_btn.sent_values[-1] == (0, True))
    cs._rec_btn.listeners[0](1)
    check("REC button (note 82) toggles session_record on",
          inst.song.session_record is True and inst.song.record_mode is False and
          last_sysex(inst.sent, 0x01)[11] == 1 and cs._rec_btn.sent_values[-1] == (127, True))
    inst.song.metronome = True
    for fn in inst.song.listeners["metro"]:
        fn()
    check("metronome listener pushes metro=1", last_sysex(inst.sent, 0x01)[12] == 1)

    # ---- bank offset: names follow the window and state carries the bank ----
    check("initial bank 0 watches track name listeners 0..3 only",
          all(len(t.name_listeners) == 1 for t in inst.song.tracks[:4]) and
          all(len(t.name_listeners) == 0 for t in inst.song.tracks[4:]))
    inst.sent.clear()
    inst.song.tracks[1].name = "Bass"
    for fn in list(inst.song.tracks[1].name_listeners):
        fn()
    names = [m for m in inst.sent if len(m) == 16 and m[5] == 0x02]
    check("renaming watched track pushes updated SysEx 02 names",
          [bytes(m[7:15]).decode() for m in names] == ["Trk 1   ", "Bass    ", "Trk 3   ", "Trk 4   "])

    inst.sent.clear()
    cs._session.offset = 4
    for fn in cs._session.offset_listeners:
        fn()
    names = [m for m in inst.sent if len(m) == 16 and m[5] == 0x02]
    check("offset 4: names are tracks 5 and 6 then ---- ----",
          [bytes(m[7:15]).decode() for m in names] == ["Trk 5   ", "Trk 6   ", "----    ", "----    "])
    check("offset 4: state bank = 4", last_sysex(inst.sent, 0x01)[8] == 4)
    check("offset 4: name listeners rebound to tracks 4..5 only",
          all(len(t.name_listeners) == 0 for t in inst.song.tracks[:4]) and
          all(len(t.name_listeners) == 1 for t in inst.song.tracks[4:]))

    inst.sent.clear()
    inst.song.tracks.append(Track("Lead"))
    for fn in list(inst.song.visible_tracks_listeners):
        fn()
    names = [m for m in inst.sent if len(m) == 16 and m[5] == 0x02]
    check("adding track + visible_tracks listener pushes updated names",
          [bytes(m[7:15]).decode() for m in names] == ["Trk 5   ", "Trk 6   ", "Lead    ", "----    "])
    check("adding track + visible_tracks listener watches new track",
          len(inst.song.tracks[6].name_listeners) == 1)
    inst.sent.clear()
    inst.song.tracks[6].name = "Pad"
    for fn in list(inst.song.tracks[6].name_listeners):
        fn()
    names = [m for m in inst.sent if len(m) == 16 and m[5] == 0x02]
    check("renaming newly added track pushes updated SysEx 02",
          [bytes(m[7:15]).decode() for m in names] == ["Trk 5   ", "Trk 6   ", "Pad     ", "----    "])
    inst.sent.clear()
    removed = inst.song.tracks.pop(5)
    for fn in list(inst.song.visible_tracks_listeners):
        fn()
    names = [m for m in inst.sent if len(m) == 16 and m[5] == 0x02]
    check("removing track + visible_tracks listener unbinds and pushes names",
          len(removed.name_listeners) == 0 and
          [bytes(m[7:15]).decode() for m in names] == ["Trk 5   ", "Pad     ", "----    ", "----    "])

    # ---- the firmware's view of every emitted frame (sk_live_sysex) ----
    ok = True
    for m in inst.sent:
        if m[0] != 0xF0 or m[1:5] != (0x7D, 0x53, 0x4B, 0x4D) or m[-1] != 0xF7:
            ok = False
        if m[5] == 0x01 and len(m) < 14:
            ok = False
        if m[5] == 0x02 and len(m) < 16:
            ok = False
    check("every SysEx has the F0 7D 53 4B 4D .. F7 frame and the firmware's minimum length", ok)

    # ---- disconnect() removes every registered listener and calls base ----
    cs.disconnect()
    check("disconnect() calls ControlSurface.disconnect", cs.super_disconnected)
    check("disconnect() removes all song and view listeners",
          all(len(v) == 0 for v in inst.song.listeners.values()) and
          len(inst.song.track_listeners) == 0 and
          len(inst.song.visible_tracks_listeners) == 0 and
          len(inst.song.appointed_device_listeners) == 0)
    check("disconnect() removes all track name listeners",
          all(len(t.name_listeners) == 0 for t in inst.song.tracks))
    check("disconnect() removes session offset and button listeners",
          len(cs._session.offset_listeners) == 0 and
          all(len(b.listeners) == 0 for b in (
              cs._face_btn, cs._padface_btn, cs._keys_btn, cs._capture_btn, cs._rec_btn)))

    print("ableton surface: " + ("FAIL" if fail else "ok"))
    return 1 if fail else 0


if __name__ == "__main__":
    sys.exit(main())
