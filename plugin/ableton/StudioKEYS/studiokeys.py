# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Rinaldo Jonathan (LangitCinta! StageLabs)
"""Ableton Live remote script for StudioKEYS Micro (_Framework).

Protocol matches firmware/src/sk_live.c — custom StudioKEYS Live map.
"""
from __future__ import absolute_import, print_function, unicode_literals

import Live
from _Framework.ControlSurface import ControlSurface
from _Framework.ButtonElement import ButtonElement
from _Framework.EncoderElement import EncoderElement
from _Framework.SliderElement import SliderElement
from _Framework.InputControlElement import MIDI_NOTE_TYPE, MIDI_CC_TYPE
from _Framework.SessionComponent import SessionComponent
from _Framework.MixerComponent import MixerComponent
from _Framework.TransportComponent import TransportComponent
from _Framework.DeviceComponent import DeviceComponent
from _Framework.DrumGroupComponent import DrumGroupComponent
from _Framework.ButtonMatrixElement import ButtonMatrixElement

from . import midi as M

SYSEX_HDR = (0xF0, 0x7D, 0x53, 0x4B, 0x4D)


class StudioKEYS(ControlSurface):
    def __init__(self, c_instance):
        ControlSurface.__init__(self, c_instance)
        with self.component_guard():
            self._face = 0  # 0 session, 1 mixer
            self._pad_face = 0  # 0 clips, 1 drums
            self._keys_to_daw = False
            self._suggested_input_port = "StudioKEYS Live"
            self._suggested_output_port = "StudioKEYS Live"

            self._session = SessionComponent(M.NUM_TRACKS, M.NUM_SCENES)
            self._session.name = "Session"
            self._mixer = MixerComponent(M.NUM_TRACKS)
            self._mixer.name = "Mixer"
            self._transport = TransportComponent()
            self._device = DeviceComponent()
            self._device.name = "Device"
            self.set_device_component(self._device)
            self._drums = DrumGroupComponent()
            self._drums.name = "Drums"

            self._watched_tracks = []
            self._build_controls()
            self._session.set_mixer(self._mixer)   # bank buttons move the mixer strips too
            self.set_highlighting_session_component(self._session)
            self._bind_device()                    # Session-face 8 knobs need a device to drive
            try:
                if hasattr(self.song(), "add_appointed_device_listener"):
                    self.song().add_appointed_device_listener(self._on_appointed_device)
            except Exception:
                pass
            try:
                self.song().view.add_selected_track_listener(self._on_selected_track)
            except Exception:
                pass
            try:
                if hasattr(self.song(), "add_visible_tracks_listener"):
                    self.song().add_visible_tracks_listener(self._on_visible_tracks)
            except Exception:
                pass
            self._apply_face()
            self._apply_pads()
            self.show_message("StudioKEYS Micro")
            self.song().add_is_playing_listener(self._push_state)
            self._rec_prop = None
            if hasattr(self.song(), "add_session_record_listener"):
                self.song().add_session_record_listener(self._push_state)
                self._rec_prop = "session_record"
            elif hasattr(self.song(), "add_record_mode_listener"):
                self.song().add_record_mode_listener(self._push_state)
                self._rec_prop = "record_mode"
            if hasattr(self.song(), "add_metronome_listener"):   # only newer Live versions
                self.song().add_metronome_listener(self._push_state)
            self._push_state()
            self._bind_track_name_listeners()
            self._push_names()

    def _remove_listener(self, target, prop, fn):
        if target is None:
            return
        rem = getattr(target, "remove_%s_listener" % prop, None)
        if rem is None:
            return
        has = getattr(target, "%s_has_listener" % prop, None)
        try:
            if has is None or has(fn):
                rem(fn)
        except Exception:
            pass

    def disconnect(self):
        song = self.song()
        self._unbind_track_name_listeners()
        self._remove_listener(song, "visible_tracks", self._on_visible_tracks)
        self._remove_listener(song, "appointed_device", self._on_appointed_device)
        self._remove_listener(song, "is_playing", self._push_state)
        rec_prop = getattr(self, "_rec_prop", None)
        if rec_prop is not None:
            self._remove_listener(song, rec_prop, self._push_state)
        self._remove_listener(song, "metronome", self._push_state)
        try:
            view = song.view
        except Exception:
            view = None
        self._remove_listener(view, "selected_track", self._on_selected_track)
        self._remove_listener(getattr(self, "_session", None), "offset", self._on_offset)
        for btn_attr, fn in (
            ("_face_btn", self._on_face),
            ("_padface_btn", self._on_pad_face),
            ("_keys_btn", self._on_keys),
            ("_capture_btn", self._on_capture),
            ("_rec_btn", self._on_session_record),
        ):
            self._remove_listener(getattr(self, btn_attr, None), "value", fn)
        ControlSurface.disconnect(self)

    def _btn(self, note):
        return ButtonElement(True, MIDI_NOTE_TYPE, 0, note)

    def _rel(self, cc):
        # Firmware sends 64+Δ (same as MIDI CTRL knobs).
        return EncoderElement(
            MIDI_CC_TYPE, 0, cc, Live.MidiMap.MapMode.relative_smooth_binary_offset
        )

    def _abs(self, cc):
        return SliderElement(MIDI_CC_TYPE, 0, cc)

    def _build_controls(self):
        pad_buttons = [self._btn(M.PAD0 + i) for i in range(8)]
        self._clip_matrix = ButtonMatrixElement(
            rows=[pad_buttons[0:4], pad_buttons[4:8]]
        )
        self._drum_matrix = ButtonMatrixElement(rows=[pad_buttons])

        # _Framework takes (down, up) for scenes and (right, left) for tracks.
        self._session.set_scene_bank_buttons(self._btn(M.SCENE_P), self._btn(M.SCENE_M))
        self._session.set_track_bank_buttons(self._btn(M.BANK_P), self._btn(M.BANK_M))
        self._session.set_stop_all_clips_button(self._btn(M.STOP_ALL))

        self._mute_btns = [self._btn(M.MUTE0 + i) for i in range(4)]
        self._solo_btns = [self._btn(M.SOLO0 + i) for i in range(4)]
        self._arm_btns = [self._btn(M.ARM0 + i) for i in range(4)]
        self._sel_btns = [self._btn(M.SEL0 + i) for i in range(4)]
        self._volumes = [self._abs(M.CC_FADER0 + i) for i in range(4)]
        self._pans = [self._rel(M.CC_KNOB0 + i) for i in range(4)]
        self._sends = [self._rel(M.CC_KNOB0 + 4 + i) for i in range(4)]
        self._macros = [self._rel(M.CC_KNOB0 + i) for i in range(8)]

        for i in range(4):
            strip = self._mixer.channel_strip(i)
            strip.set_mute_button(self._mute_btns[i])
            strip.set_solo_button(self._solo_btns[i])
            strip.set_arm_button(self._arm_btns[i])
            strip.set_select_button(self._sel_btns[i])
            strip.set_volume_control(self._volumes[i])

        self._transport.set_play_button(self._btn(M.PLAY))
        self._transport.set_stop_button(self._btn(M.STOP))
        self._transport.set_metronome_button(self._btn(M.METRO))
        self._rec_btn = self._btn(M.REC)
        self._rec_btn.add_value_listener(self._on_session_record)

        self._face_btn = self._btn(M.FACE)
        self._face_btn.add_value_listener(self._on_face)
        self._padface_btn = self._btn(M.PADFACE)
        self._padface_btn.add_value_listener(self._on_pad_face)
        self._keys_btn = self._btn(M.KEYS)
        self._keys_btn.add_value_listener(self._on_keys)
        self._capture_btn = self._btn(M.CAPTURE)
        self._capture_btn.add_value_listener(self._on_capture)

        try:
            self._session.add_offset_listener(self._on_offset)
        except Exception:
            pass

    def _on_offset(self, *_a):
        self._bind_track_name_listeners()
        self._push_names()
        self._push_state()

    def _on_visible_tracks(self, *_a):
        self._bind_track_name_listeners()
        self._push_names()

    def _unbind_track_name_listeners(self):
        for track in self._watched_tracks:
            try:
                if hasattr(track, "remove_name_listener"):
                    if not hasattr(track, "name_has_listener") or track.name_has_listener(self._push_names):
                        track.remove_name_listener(self._push_names)
            except Exception:
                pass
        self._watched_tracks = []

    def _bind_track_name_listeners(self):
        self._unbind_track_name_listeners()
        try:
            tracks = self.song().visible_tracks
        except Exception:
            return
        try:
            offset = int(self._session.track_offset())
        except Exception:
            offset = 0
        for i in range(M.NUM_TRACKS):
            idx = offset + i
            if idx >= len(tracks):
                break
            track = tracks[idx]
            try:
                if hasattr(track, "add_name_listener"):
                    if not hasattr(track, "name_has_listener") or not track.name_has_listener(self._push_names):
                        track.add_name_listener(self._push_names)
                        self._watched_tracks.append(track)
            except Exception:
                pass

    def _apply_pads(self):
        if self._pad_face:
            self._session.set_clip_launch_buttons(None)
            self._drums.set_drum_group_device(self._find_drum_device())
            try:
                self._drums.set_matrix(self._drum_matrix)
            except Exception:
                pass
        else:
            try:
                self._drums.set_matrix(None)
            except Exception:
                pass
            self._session.set_clip_launch_buttons(self._clip_matrix)

    def _find_drum_device(self):
        track = self.song().view.selected_track
        if track is None:
            return None
        for d in track.devices:
            if d.can_have_drum_pads:
                return d
        return None

    def _bind_device(self):
        song = self.song()
        dev = None
        try:
            dev = song.appointed_device
        except Exception:
            dev = None
        if dev is None:
            try:
                track = song.view.selected_track
                if track is not None and len(track.devices) > 0:
                    dev = track.devices[0]
            except Exception:
                dev = None
        try:
            self._device.set_device(dev)
        except Exception:
            pass

    def _on_appointed_device(self, *_a):
        self._bind_device()

    def _on_selected_track(self, *_a):
        self._bind_device()
        if self._pad_face:
            self._drums.set_drum_group_device(self._find_drum_device())

    def _apply_face(self):
        if self._face:
            self._device.set_parameter_controls(None)
            for i in range(4):
                strip = self._mixer.channel_strip(i)
                strip.set_pan_control(self._pans[i])
                try:
                    strip.set_send_controls((self._sends[i],))
                except Exception:
                    pass
        else:
            for i in range(4):
                strip = self._mixer.channel_strip(i)
                strip.set_pan_control(None)
                try:
                    strip.set_send_controls(None)
                except Exception:
                    pass
            self._device.set_parameter_controls(tuple(self._macros))

    def _on_face(self, value):
        if value:
            self._face ^= 1
            self._apply_face()
            self.show_message("MIXER" if self._face else "SESSION")
            self._push_state()

    def _on_pad_face(self, value):
        if value:
            self._pad_face ^= 1
            self._apply_pads()
            self.show_message("DRUM PADS" if self._pad_face else "CLIP PADS")
            self._push_state()

    def _on_keys(self, value):
        if value:
            self._keys_to_daw = not self._keys_to_daw
            self.show_message("KEYS -> LIVE" if self._keys_to_daw else "KEYS -> SYNTH")
            self._push_state()

    def _is_recording(self):
        song = self.song()
        if hasattr(song, "session_record"):
            return bool(song.session_record)
        return bool(song.record_mode)

    def _on_session_record(self, value):
        if value:
            song = self.song()
            if hasattr(song, "session_record"):
                try:
                    song.session_record = not song.session_record
                except Exception:
                    pass
            else:
                try:
                    song.record_mode = not song.record_mode
                except Exception:
                    pass
            self._push_state()

    def _on_capture(self, value):
        if value and hasattr(self.song(), "capture_midi"):
            try:
                self.song().capture_midi()
            except Exception:
                pass

    def _push_state(self, *_a):
        song = self.song()
        rec = self._is_recording()
        bank = 0
        try:
            bank = int(self._session.track_offset())
        except Exception:
            bank = 0
        payload = (
            0x01,
            self._face & 1,
            self._pad_face & 1,
            bank & 0x7F,
            1 if self._keys_to_daw else 0,
            1 if song.is_playing else 0,
            1 if rec else 0,
            1 if song.metronome else 0,
        )
        self._send_midi(SYSEX_HDR + payload + (0xF7,))
        if hasattr(self, "_rec_btn") and hasattr(self._rec_btn, "send_value"):
            try:
                self._rec_btn.send_value(127 if rec else 0, True)
            except Exception:
                pass

    def _push_names(self, *_a):
        tracks = self.song().visible_tracks
        try:
            offset = int(self._session.track_offset())
        except Exception:
            offset = 0
        for i in range(M.NUM_TRACKS):
            name = "----"
            idx = offset + i
            if idx < len(tracks):
                name = (tracks[idx].name or "")[:8]
            raw = tuple(ord(c) & 0x7F for c in name.ljust(8)[:8])
            self._send_midi(SYSEX_HDR + (0x02, i) + raw + (0xF7,))
