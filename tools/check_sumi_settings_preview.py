#!/usr/bin/env python3
"""Exercise the Sumi settings DLL and preview IPC without registering an IME."""

from __future__ import annotations

import argparse
from contextlib import contextmanager
import ctypes
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time


SERVER_NAME = "sumi_settings_preview_server.exe"
BACKEND_NAME = "sumi_settings_backend.dll"
UNAVAILABLE, OK, CONFLICT, WRITE_FAILED, INVALID_EDIT = range(5)
EDIT_LIVE, EDIT_FONT, EDIT_SIZE = 1, 2, 4
EDIT_INDICATOR, EDIT_MODES = 8, 16
EDIT_ICON_WEIGHT, EDIT_CANDIDATE_TYPEFACE = 32, 64
EDIT_UNCONVERTED_UNDERLINE, EDIT_CONVERTED_UNDERLINE = 128, 256
EDIT_PREEDIT_UNDERLINES = 512
EDIT_HIRAGANA_UNDERLINE_WEIGHT = 1024
EDIT_HIRAGANA_UNDERLINE_PATTERN = 2048
EDIT_CONVERSION_TARGET_EMPHASIS = 4096
EDIT_DIGIT_WIDTH, EDIT_SYMBOL_WIDTH = 8192, 16384
EDIT_HIRAGANA_LEVEL, EDIT_OTHER_LEVEL = 32768, 65536
DIRECT_MODE, HALF_ASCII_MODE, FULL_ASCII_MODE, ALL_MODES = 1, 8, 16, 63
YU_GOTHIC_MEDIUM, MEIRYO, YU_MINCHO = 0, 1, 2
ZEN_NEW, ZEN_ANTIQUE, BIZ_UD_GOTHIC = 5, 6, 7
DEFAULT_SIZE, TEST_SIZE = 100, 115
DICT_OK, DICT_CONFLICT, DICT_READ_FAILED = 1, 2, 4
DICT_WRITE_FAILED, DICT_INVALID, DICT_DUPLICATE = 5, 6, 7
CREATE_DICT, RENAME_DICT, DELETE_DICT, ADD_WORD, EDIT_WORD, DELETE_WORD = range(6)
NOUN = 1


class Snapshot(ctypes.Structure):
    _fields_ = [
        ("revision", ctypes.c_uint64),
        ("live_conversion", ctypes.c_int32),
        ("mode_icon_font", ctypes.c_int32),
        ("mode_icon_size_percent", ctypes.c_uint32),
    ]


class Edit(ctypes.Structure):
    _fields_ = [
        ("fields", ctypes.c_uint32),
        ("live_conversion", ctypes.c_int32),
        ("mode_icon_font", ctypes.c_int32),
        ("mode_icon_size_percent", ctypes.c_uint32),
    ]


class SnapshotV4(ctypes.Structure):
    _fields_ = Snapshot._fields_ + [
        ("mode_indicator", ctypes.c_int32),
        ("enabled_input_modes", ctypes.c_uint32),
    ]


class EditV4(ctypes.Structure):
    _fields_ = Edit._fields_ + [
        ("mode_indicator", ctypes.c_int32),
        ("enabled_input_modes", ctypes.c_uint32),
    ]


class SnapshotV5(ctypes.Structure):
    _fields_ = [
        ("base", SnapshotV4),
        ("mode_icon_weight", ctypes.c_uint32),
        ("candidate_font", ctypes.c_int32),
        ("candidate_font_weight", ctypes.c_uint32),
    ]


class EditV5(ctypes.Structure):
    _fields_ = [("base", EditV4)] + SnapshotV5._fields_[1:]


class SnapshotV6(ctypes.Structure):
    _fields_ = [
        ("base", SnapshotV5),
        ("unconverted", ctypes.c_int32),
        ("bold_converted", ctypes.c_int32),
    ]


class EditV6(ctypes.Structure):
    _fields_ = [("base", EditV5)] + SnapshotV6._fields_[1:]


class SnapshotV7(ctypes.Structure):
    _fields_ = SnapshotV6._fields_ + [("show_preedit_underlines", ctypes.c_int32)]


class EditV7(ctypes.Structure):
    _fields_ = EditV6._fields_ + [("show_preedit_underlines", ctypes.c_int32)]


class SnapshotV8(ctypes.Structure):
    _fields_ = [("base", SnapshotV7), ("bold_hiragana", ctypes.c_int32)]


class EditV8(ctypes.Structure):
    _fields_ = [("base", EditV7), ("bold_hiragana", ctypes.c_int32)]


class SnapshotV9(ctypes.Structure):
    _fields_ = SnapshotV8._fields_ + [
        ("dashed_hiragana", ctypes.c_int32),
        ("emphasize_target", ctypes.c_int32),
    ]


class EditV9(ctypes.Structure):
    _fields_ = [("base", EditV7)] + SnapshotV9._fields_[1:]


class SnapshotV10(ctypes.Structure):
    _fields_ = [
        ("base", SnapshotV9),
        ("half_width_digits", ctypes.c_int32),
        ("half_width_symbols", ctypes.c_int32),
    ]


class EditV10(ctypes.Structure):
    _fields_ = [("base", EditV9)] + SnapshotV10._fields_[1:]


class SnapshotV11(ctypes.Structure):
    _fields_ = [
        ("base", SnapshotV10),
        ("hiragana_level", ctypes.c_uint32),
        ("other_level", ctypes.c_uint32),
    ]


class EditV11(ctypes.Structure):
    _fields_ = [("base", EditV10)] + SnapshotV11._fields_[1:]


DictionaryNameCallback = ctypes.CFUNCTYPE(
    ctypes.c_bool, ctypes.c_void_p, ctypes.c_uint64, ctypes.c_wchar_p,
)
DictionaryWordCallback = ctypes.CFUNCTYPE(
    ctypes.c_bool, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_int32,
    ctypes.c_wchar_p, ctypes.c_wchar_p, ctypes.c_wchar_p,
)
PosCallback = ctypes.CFUNCTYPE(
    ctypes.c_bool, ctypes.c_void_p, ctypes.c_int32, ctypes.c_wchar_p,
)


class DictionaryVisitor(ctypes.Structure):
    _fields_ = [
        ("context", ctypes.c_void_p),
        ("dictionary", DictionaryNameCallback),
        ("word", DictionaryWordCallback),
    ]


class DictionaryPage(ctypes.Structure):
    _fields_ = [
        ("id", ctypes.c_uint64),
        ("revision", ctypes.c_uint64),
        ("total_matches", ctypes.c_uint32),
    ]


class DictionaryEdit(ctypes.Structure):
    _fields_ = [
        ("action", ctypes.c_int32),
        ("dictionary_id", ctypes.c_uint64),
        ("expected_revision", ctypes.c_uint64),
        ("word_index", ctypes.c_uint32),
        ("pos", ctypes.c_int32),
        ("name", ctypes.c_wchar_p),
        ("reading", ctypes.c_wchar_p),
        ("word", ctypes.c_wchar_p),
        ("comment", ctypes.c_wchar_p),
    ]


class Settings:
    def __init__(self, bundle: Path) -> None:
        self.dll = ctypes.CDLL(str(bundle / BACKEND_NAME))
        revision = ctypes.POINTER(ctypes.c_uint64)
        enabled = ctypes.POINTER(ctypes.c_int32)
        self.dll.SumiReadLiveConversionV1.argtypes = [revision, enabled]
        self.dll.SumiReadLiveConversionV1.restype = ctypes.c_int32
        self.dll.SumiSaveLiveConversionV1.argtypes = [
            ctypes.c_uint64, ctypes.c_int32, revision, enabled,
        ]
        self.dll.SumiSaveLiveConversionV1.restype = ctypes.c_int32
        self.dll.SumiReadSettingsV3.argtypes = [ctypes.POINTER(Snapshot)]
        self.dll.SumiReadSettingsV3.restype = ctypes.c_int32
        self.dll.SumiPatchSettingsV3.argtypes = [
            ctypes.c_uint64, ctypes.POINTER(Edit), ctypes.POINTER(Snapshot),
        ]
        self.dll.SumiPatchSettingsV3.restype = ctypes.c_int32
        self.dll.SumiReadSettingsV4.argtypes = [ctypes.POINTER(SnapshotV4)]
        self.dll.SumiReadSettingsV4.restype = ctypes.c_int32
        self.dll.SumiPatchSettingsV4.argtypes = [
            ctypes.c_uint64, ctypes.POINTER(EditV4), ctypes.POINTER(SnapshotV4),
        ]
        self.dll.SumiPatchSettingsV4.restype = ctypes.c_int32
        self.dll.SumiReadSettingsV5.argtypes = [ctypes.POINTER(SnapshotV5)]
        self.dll.SumiReadSettingsV5.restype = ctypes.c_int32
        self.dll.SumiPatchSettingsV5.argtypes = [
            ctypes.c_uint64, ctypes.POINTER(EditV5), ctypes.POINTER(SnapshotV5),
        ]
        self.dll.SumiPatchSettingsV5.restype = ctypes.c_int32
        self.dll.SumiReadSettingsV6.argtypes = [ctypes.POINTER(SnapshotV6)]
        self.dll.SumiReadSettingsV6.restype = ctypes.c_int32
        self.dll.SumiPatchSettingsV6.argtypes = [
            ctypes.c_uint64, ctypes.POINTER(EditV6), ctypes.POINTER(SnapshotV6),
        ]
        self.dll.SumiPatchSettingsV6.restype = ctypes.c_int32
        self.dll.SumiReadSettingsV7.argtypes = [ctypes.POINTER(SnapshotV7)]
        self.dll.SumiReadSettingsV7.restype = ctypes.c_int32
        self.dll.SumiPatchSettingsV7.argtypes = [
            ctypes.c_uint64, ctypes.POINTER(EditV7), ctypes.POINTER(SnapshotV7),
        ]
        self.dll.SumiPatchSettingsV7.restype = ctypes.c_int32
        self.dll.SumiReadSettingsV8.argtypes = [ctypes.POINTER(SnapshotV8)]
        self.dll.SumiReadSettingsV8.restype = ctypes.c_int32
        self.dll.SumiPatchSettingsV8.argtypes = [
            ctypes.c_uint64, ctypes.POINTER(EditV8), ctypes.POINTER(SnapshotV8),
        ]
        self.dll.SumiPatchSettingsV8.restype = ctypes.c_int32
        self.dll.SumiReadSettingsV9.argtypes = [ctypes.POINTER(SnapshotV9)]
        self.dll.SumiReadSettingsV9.restype = ctypes.c_int32
        self.dll.SumiPatchSettingsV9.argtypes = [
            ctypes.c_uint64, ctypes.POINTER(EditV9), ctypes.POINTER(SnapshotV9),
        ]
        self.dll.SumiPatchSettingsV9.restype = ctypes.c_int32
        self.dll.SumiReadSettingsV10.argtypes = [ctypes.POINTER(SnapshotV10)]
        self.dll.SumiReadSettingsV10.restype = ctypes.c_int32
        self.dll.SumiPatchSettingsV10.argtypes = [
            ctypes.c_uint64, ctypes.POINTER(EditV10), ctypes.POINTER(SnapshotV10),
        ]
        self.dll.SumiPatchSettingsV10.restype = ctypes.c_int32
        self.dll.SumiReadSettingsV11.argtypes = [ctypes.POINTER(SnapshotV11)]
        self.dll.SumiReadSettingsV11.restype = ctypes.c_int32
        self.dll.SumiPatchSettingsV11.argtypes = [
            ctypes.c_uint64, ctypes.POINTER(EditV11), ctypes.POINTER(SnapshotV11),
        ]
        self.dll.SumiPatchSettingsV11.restype = ctypes.c_int32
        self.dll.SumiExportSettingsV1.argtypes = [ctypes.c_wchar_p]
        self.dll.SumiExportSettingsV1.restype = ctypes.c_int32
        self.dll.SumiRestoreSettingsV1.argtypes = [ctypes.c_wchar_p, ctypes.c_uint64]
        self.dll.SumiRestoreSettingsV1.restype = ctypes.c_int32
        self.dll.SumiReadUserDictionaryV1.argtypes = [
            ctypes.c_uint64, ctypes.c_wchar_p, ctypes.c_uint32,
            ctypes.POINTER(DictionaryVisitor), ctypes.POINTER(DictionaryPage),
        ]
        self.dll.SumiReadUserDictionaryV1.restype = ctypes.c_int32
        self.dll.SumiEditUserDictionaryV1.argtypes = [
            ctypes.POINTER(DictionaryEdit), ctypes.POINTER(ctypes.c_uint64),
        ]
        self.dll.SumiEditUserDictionaryV1.restype = ctypes.c_int32
        self.dll.SumiVisitDictionaryPosV1.argtypes = [PosCallback, ctypes.c_void_p]
        self.dll.SumiVisitDictionaryPosV1.restype = ctypes.c_int32

    def underlines(self):
        result = SnapshotV6()
        status = self.dll.SumiReadSettingsV6(ctypes.byref(result))
        return status, result.base.base.revision, result.unconverted, result.bold_converted

    def patch_underlines(self, revision, unconverted, bold_converted):
        result = SnapshotV6()
        fields = EDIT_UNCONVERTED_UNDERLINE | EDIT_CONVERTED_UNDERLINE
        edit = EditV6(EditV5(EditV4(fields)), unconverted, bold_converted)
        status = self.dll.SumiPatchSettingsV6(
            revision, ctypes.byref(edit), ctypes.byref(result),
        )
        return status, result.base.base.revision

    def underline_visibility(self):
        result = SnapshotV7()
        status = self.dll.SumiReadSettingsV7(ctypes.byref(result))
        return status, result.base.base.revision, result.show_preedit_underlines

    def patch_underline_visibility(self, revision, show):
        result = SnapshotV7()
        edit = EditV7(EditV5(EditV4(EDIT_PREEDIT_UNDERLINES)),
                      show_preedit_underlines=show)
        status = self.dll.SumiPatchSettingsV7(
            revision, ctypes.byref(edit), ctypes.byref(result),
        )
        return status, result.base.base.revision

    def underline_weights(self):
        result = SnapshotV8()
        status = self.dll.SumiReadSettingsV8(ctypes.byref(result))
        return (status, result.base.base.base.revision, result.bold_hiragana,
                result.base.bold_converted)

    def patch_hiragana_weight(self, revision, bold):
        result = SnapshotV8()
        edit = EditV8(EditV7(EditV5(EditV4(EDIT_HIRAGANA_UNDERLINE_WEIGHT))), bold)
        status = self.dll.SumiPatchSettingsV8(
            revision, ctypes.byref(edit), ctypes.byref(result),
        )
        return status, result.base.base.base.revision

    def underline_styles(self):
        result = SnapshotV9()
        status = self.dll.SumiReadSettingsV9(ctypes.byref(result))
        return (status, result.base.base.base.revision, result.dashed_hiragana,
                result.emphasize_target)

    def patch_underline_styles(self, revision, *, dashed=None, emphasis=None):
        result = SnapshotV9()
        fields = ((EDIT_HIRAGANA_UNDERLINE_PATTERN if dashed is not None else 0)
                  | (EDIT_CONVERSION_TARGET_EMPHASIS if emphasis is not None else 0))
        edit = EditV9(EditV7(EditV5(EditV4(fields))),
                      dashed_hiragana=dashed or 0, emphasize_target=emphasis or 0)
        status = self.dll.SumiPatchSettingsV9(
            revision, ctypes.byref(edit), ctypes.byref(result),
        )
        return status, result.base.base.base.revision

    def input_width(self):
        result = SnapshotV10()
        status = self.dll.SumiReadSettingsV10(ctypes.byref(result))
        return (status, result.base.base.base.base.revision,
                result.half_width_digits, result.half_width_symbols)

    def patch_input_width(self, revision, *, digits=None, symbols=None):
        fields = ((EDIT_DIGIT_WIDTH if digits is not None else 0)
                  | (EDIT_SYMBOL_WIDTH if symbols is not None else 0))
        edit = EditV10(EditV9(EditV7(EditV5(EditV4(fields)))),
                       half_width_digits=digits or 0, half_width_symbols=symbols or 0)
        result = SnapshotV10()
        status = self.dll.SumiPatchSettingsV10(
            revision, ctypes.byref(edit), ctypes.byref(result),
        )
        return (status, result.base.base.base.base.revision,
                result.half_width_digits, result.half_width_symbols)

    def underline_levels(self):
        result = SnapshotV11()
        status = self.dll.SumiReadSettingsV11(ctypes.byref(result))
        return (status, result.base.base.base.base.base.revision,
                result.hiragana_level, result.other_level)

    def patch_underline_levels(self, revision, *, hiragana=None, other=None):
        fields = ((EDIT_HIRAGANA_LEVEL if hiragana is not None else 0)
                  | (EDIT_OTHER_LEVEL if other is not None else 0))
        edit = EditV11(EditV10(EditV9(EditV7(EditV5(EditV4(fields))))),
                       hiragana_level=hiragana or 0, other_level=other or 0)
        result = SnapshotV11()
        status = self.dll.SumiPatchSettingsV11(
            revision, ctypes.byref(edit), ctypes.byref(result),
        )
        return (status, result.base.base.base.base.base.revision,
                result.hiragana_level, result.other_level)

    def typefaces(self):
        result = SnapshotV5()
        status = self.dll.SumiReadSettingsV5(ctypes.byref(result))
        return (status, result.base.revision, result.base.mode_icon_font,
                result.mode_icon_weight, result.candidate_font,
                result.candidate_font_weight)

    def patch_typefaces(self, revision, icon, weight, candidate, candidate_weight):
        result = SnapshotV5()
        fields = EDIT_FONT | EDIT_ICON_WEIGHT | EDIT_CANDIDATE_TYPEFACE
        edit = EditV5(EditV4(fields, mode_icon_font=icon),
                      weight, candidate, candidate_weight)
        status = self.dll.SumiPatchSettingsV5(
            revision, ctypes.byref(edit), ctypes.byref(result),
        )
        return status, result.base.revision

    def dictionary(self, selected=0, query="", offset=0):
        names, words = [], []

        @DictionaryNameCallback
        def name(_ctx, dictionary_id, label):
            names.append((dictionary_id, label))
            return True

        @DictionaryWordCallback
        def word(_ctx, index, pos, reading, value, comment):
            words.append((index, pos, reading, value, comment))
            return True

        result = DictionaryPage()
        visitor = DictionaryVisitor(None, name, word)
        status = self.dll.SumiReadUserDictionaryV1(
            selected, query, offset, ctypes.byref(visitor), ctypes.byref(result),
        )
        return status, result, names, words

    def edit_dictionary(self, action, page=None, *, index=0, pos=NOUN,
                        name="", reading="", word="", comment=""):
        edit = DictionaryEdit(action, page.id if page else 0,
                              page.revision if page else 0, index, pos,
                              name, reading, word, comment)
        selected = ctypes.c_uint64()
        status = self.dll.SumiEditUserDictionaryV1(
            ctypes.byref(edit), ctypes.byref(selected),
        )
        return status, selected.value

    def parts_of_speech(self):
        parts = {}

        @PosCallback
        def visit(_ctx, pos, label):
            parts[pos] = label
            return True

        status = self.dll.SumiVisitDictionaryPosV1(visit, None)
        require(status == DICT_OK, "Could not enumerate parts of speech")
        return parts

    def read(self) -> tuple[int, int, int]:
        revision, enabled = ctypes.c_uint64(), ctypes.c_int32()
        status = self.dll.SumiReadLiveConversionV1(
            ctypes.byref(revision), ctypes.byref(enabled),
        )
        return status, revision.value, enabled.value

    def save(self, revision: int, enabled: int) -> tuple[int, int, int]:
        updated, saved = ctypes.c_uint64(), ctypes.c_int32()
        status = self.dll.SumiSaveLiveConversionV1(
            revision, enabled, ctypes.byref(updated), ctypes.byref(saved),
        )
        return status, updated.value, saved.value

    def read_settings(self) -> tuple[int, int, int, int, int]:
        current = Snapshot()
        status = self.dll.SumiReadSettingsV3(ctypes.byref(current))
        return (
            status, current.revision, current.live_conversion, current.mode_icon_font,
            current.mode_icon_size_percent,
        )

    def patch(self, revision: int, edit: Edit) -> tuple[int, int, int, int, int]:
        current = Snapshot()
        status = self.dll.SumiPatchSettingsV3(
            revision, ctypes.byref(edit), ctypes.byref(current),
        )
        return (
            status, current.revision, current.live_conversion, current.mode_icon_font,
            current.mode_icon_size_percent,
        )


    def windows_settings(self) -> tuple[int, int, int, int]:
        current = SnapshotV4()
        status = self.dll.SumiReadSettingsV4(ctypes.byref(current))
        return status, current.revision, current.mode_indicator, current.enabled_input_modes

    def patch_windows(self, revision: int, edit: EditV4) -> tuple[int, int, int, int]:
        current = SnapshotV4()
        status = self.dll.SumiPatchSettingsV4(
            revision, ctypes.byref(edit), ctypes.byref(current),
        )
        return status, current.revision, current.mode_indicator, current.enabled_input_modes


@contextmanager
def server(bundle: Path):
    with subprocess.Popen(
        [str(bundle / SERVER_NAME)],
        cwd=bundle,
        stdin=subprocess.DEVNULL,
        creationflags=subprocess.CREATE_NO_WINDOW,
    ) as process:
        try:
            yield process
        finally:
            # Exercise persistence without relying on a graceful exit.
            # This process handle belongs solely to the copy started above.
            if process.poll() is None:
                process.terminate()
            process.wait(timeout=10)


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read_when_ready(settings: Settings, process: subprocess.Popen) -> tuple[int, int]:
    deadline = time.monotonic() + 30
    while time.monotonic() < deadline:
        if process.poll() is not None:
            raise RuntimeError(f"Preview server exited: {process.returncode}")
        status, revision, enabled = settings.read()
        if status == OK:
            require(revision != 0 and enabled in (0, 1), "Invalid settings snapshot")
            return revision, enabled
        time.sleep(0.05)
    raise RuntimeError("Preview server did not become ready")


def check_dictionary(settings: Settings, profile: Path) -> int:
    db = profile / "user_dictionary.db"
    require(settings.parts_of_speech().get(NOUN) == "名詞", "Wrong dictionary POS labels")
    status, page, names, words = settings.dictionary()
    require(status == DICT_OK and not page.id and not names and not words,
            "A fresh preview did not have an empty dictionary")
    require(not db.exists(), "Opening the dictionary wrote a file")
    status, dictionary_id = settings.edit_dictionary(CREATE_DICT, name="Sumi 試験")
    require(status == DICT_OK and dictionary_id != 0, "Could not make a dictionary")
    _, fresh, _, _ = settings.dictionary(dictionary_id)
    require(settings.edit_dictionary(ADD_WORD, fresh, reading="漢字", word="試験")[0] ==
            DICT_INVALID, "Invalid reading was accepted")
    require(settings.edit_dictionary(
        ADD_WORD, fresh, reading="テスト", word="試験用語", comment="合成データ",
    )[0] == DICT_OK, "Could not add a word")
    status, saved, names, words = settings.dictionary(dictionary_id, "テスト")
    require(status == DICT_OK and saved.total_matches == 1 and
            names == [(dictionary_id, "Sumi 試験")] and
            words == [(0, NOUN, "てすと", "試験用語", "合成データ")],
            "Search did not find the normalized word")
    require(settings.edit_dictionary(
        ADD_WORD, saved, reading="てすと", word="試験用語",
    )[0] == DICT_DUPLICATE, "A duplicate was accepted")
    require(settings.edit_dictionary(DELETE_WORD, fresh)[0] == DICT_CONFLICT,
            "A stale delete targeted a changed row")

    original = db.read_bytes()
    blocked = db.with_suffix(".db.tmp")
    blocked.mkdir()
    try:
        require(settings.edit_dictionary(
            EDIT_WORD, saved, reading="てすと", word="変更後",
        )[0] == DICT_WRITE_FAILED, "A failed write was reported as saved")
        require(db.read_bytes() == original, "A failed write changed the dictionary")
    finally:
        blocked.rmdir()
    require(settings.edit_dictionary(
        EDIT_WORD, saved, reading="てすと", word="変更後", comment="合成データ",
    )[0] == DICT_OK, "Could not edit the word")
    status, newer, _, words = settings.dictionary(dictionary_id, "変更")
    require(status == DICT_OK and len(words) == 1 and words[0][3] == "変更後",
            "Edit was not searchable")
    require(settings.edit_dictionary(
        ADD_WORD, newer, reading="べつ", word="別項目",
    )[0] == DICT_OK, "Could not add a second test word")
    status, filtered, _, words = settings.dictionary(dictionary_id, "別")
    require(status == DICT_OK and words == [(1, NOUN, "べつ", "別項目", "")],
            "Filtering changed the storage index of a word")
    require(settings.edit_dictionary(DELETE_WORD, filtered, index=words[0][0])[0] ==
            DICT_OK, "Could not delete a filtered word")
    status, remaining, _, words = settings.dictionary(dictionary_id)
    require(status == DICT_OK and len(words) == 1 and words[0][3] == "変更後",
            "Deleting a filtered word changed the wrong row")
    require(settings.edit_dictionary(RENAME_DICT, remaining, name="試験辞書")[0] ==
            DICT_OK, "Could not rename the dictionary")
    return dictionary_id


def check_backup(settings: Settings, bundle: Path, profile: Path, revision: int,
                 live: int, modes: int) -> None:
    saved = bundle / "設定.sumi-settings"
    broken = bundle / "invalid.sumi-settings"
    db = profile / "config1.db"
    directory = bundle / "not-a-file.sumi-settings"
    directory.mkdir()
    require(settings.dll.SumiExportSettingsV1(str(db)) == WRITE_FAILED,
            "Backup export tried to overwrite the settings database")
    require(settings.dll.SumiExportSettingsV1(str(directory)) == WRITE_FAILED,
            "Backup export treated a directory as a file")
    require(settings.dll.SumiExportSettingsV1(str(saved)) == OK,
            "Could not export the full configuration")
    backup = saved.read_bytes()
    require(backup.startswith(b"SumiSettingsBackup/1\n"), "Wrong backup header")
    broken.write_bytes(backup[:-1] + bytes([backup[-1] ^ 1]))

    status, changed_revision, _ = settings.save(revision, 1 - live)
    require(status == OK and changed_revision != revision,
            "Could not change a setting after backup")
    status, changed_revision = settings.patch_underline_visibility(changed_revision, 1)
    require(status == OK and settings.underline_visibility() == (OK, changed_revision, 1),
            "Could not re-enable underlines after backup")
    status, changed_revision = settings.patch_hiragana_weight(changed_revision, 0)
    require(status == OK, "Could not change hiragana weight after backup")
    status, changed_revision = settings.patch_underline_styles(
        changed_revision, dashed=0, emphasis=1,
    )
    require(status == OK, "Could not change underline styles after backup")
    status, changed_revision, digits, symbols = settings.patch_input_width(
        changed_revision, digits=0, symbols=0,
    )
    require((status, digits, symbols) == (OK, 0, 0),
            "Could not turn off the width overrides after backup")
    status, changed_revision, hira, other = settings.patch_underline_levels(
        changed_revision, hiragana=1, other=10,
    )
    require((status, hira, other) == (OK, 1, 10),
            "Could not change underline levels after backup")
    current = db.read_bytes()
    require(settings.dll.SumiRestoreSettingsV1(str(broken), changed_revision)
            == INVALID_EDIT, "Corrupt backup was accepted")
    require(settings.dll.SumiRestoreSettingsV1(str(saved), revision) == CONFLICT,
            "A stale restore overwrote a newer setting")
    locked = profile / "config1.db.tmp"
    locked.mkdir()
    try:
        require(settings.dll.SumiRestoreSettingsV1(str(saved), changed_revision)
                == WRITE_FAILED, "A failed restore was reported as saved")
        require(db.read_bytes() == current, "A rejected restore changed the file")
    finally:
        locked.rmdir()

    require(settings.dll.SumiRestoreSettingsV1(str(saved), changed_revision) == OK,
            "Could not restore a valid backup")
    status, restored, enabled = settings.read()
    require(status == OK and restored != changed_revision and enabled == live,
            "Restore did not replace the saved settings")
    require(settings.typefaces() == (OK, restored, ZEN_ANTIQUE, 500, ZEN_ANTIQUE, 700)
            and settings.underlines() == (OK, restored, 0, 0)
            and settings.underline_weights() == (OK, restored, 1, 0)
            and settings.underline_visibility() == (OK, restored, 0)
            and settings.underline_styles() == (OK, restored, 1, 0)
            and settings.underline_levels() == (OK, restored, 7, 4)
            and settings.input_width() == (OK, restored, 1, 1)
            and settings.windows_settings() == (OK, restored, 1, modes),
            "Restore did not preserve fonts, underlines, widths and input modes")


def check(bundle: Path) -> None:
    profile = bundle / "preview-profile"
    require(not profile.exists(), "Smoke test requires a new preview profile")
    settings = Settings(bundle)
    require(settings.read()[0] == UNAVAILABLE, "Read unexpectedly succeeded without a server")
    require(not profile.exists(), "Settings client created a profile without a server")

    with server(bundle) as process:
        first_revision, first_enabled = read_when_ready(settings, process)
        require(settings.read_settings() ==
                (OK, first_revision, first_enabled, YU_GOTHIC_MEDIUM, DEFAULT_SIZE),
                "New profile did not use Yu Gothic Medium at 100%")
        require(settings.windows_settings() == (OK, first_revision, 0, ALL_MODES),
                "New profile did not have the popup off and all modes available")
        other = bundle / "other-preview"
        (other / "preview-profile").mkdir(parents=True)
        shutil.copyfile(bundle / BACKEND_NAME, other / BACKEND_NAME)
        shutil.copyfile(bundle / SERVER_NAME, other / SERVER_NAME)
        require(Settings(other).read()[0] == UNAVAILABLE,
                "A backend connected to a server from a different directory")

        status, saved_revision, saved_enabled = settings.save(first_revision, 1 - first_enabled)
        require(status == OK and saved_revision != first_revision,
                f"Save did not publish a new revision (status {status})")
        require(saved_enabled == 1 - first_enabled, "Save did not change live conversion")
        status, _, _ = settings.save(first_revision, first_enabled)
        require(status == CONFLICT, f"Stale revision did not report conflict (status {status})")

        db = profile / "config1.db"
        contents = db.read_bytes()
        blocked = db.with_suffix(".db.tmp")
        blocked.mkdir()
        try:
            status, *_ = settings.patch(
                saved_revision,
                Edit(EDIT_LIVE | EDIT_FONT | EDIT_SIZE, first_enabled, MEIRYO, TEST_SIZE),
            )
            require(status == WRITE_FAILED, "Combined edit did not report write failure")
            require(settings.read_settings() ==
                    (OK, saved_revision, saved_enabled, YU_GOTHIC_MEDIUM, DEFAULT_SIZE),
                    "A failed combined edit changed the active settings")
            status, _, _ = settings.save(saved_revision, first_enabled)
            require(status == WRITE_FAILED,
                    f"A blocked write did not report failure (status {status})")
            require(settings.read() == (OK, saved_revision, saved_enabled),
                    "Write failure changed active settings or revision")
            require(db.read_bytes() == contents, "Write failure changed the stored file")
        finally:
            blocked.rmdir()

        status, retry_revision, retry_enabled = settings.save(saved_revision, first_enabled)
        require(status == OK and retry_revision != saved_revision and retry_enabled == first_enabled,
                f"Retry did not persist the requested setting (status {status})")

        # Restart with the non-default value, so falling back to defaults
        # cannot accidentally pass the persistence check.
        status, *_ = settings.patch(retry_revision, Edit(EDIT_FONT, 0, -1))
        require(status == INVALID_EDIT, "Unknown font value was accepted")
        status, *_ = settings.patch(retry_revision, Edit(EDIT_SIZE, 0, 0, 126))
        require(status == INVALID_EDIT, "Out-of-range glyph size was accepted")
        status, final_revision, final_enabled, final_font, final_size = settings.patch(
            retry_revision,
            Edit(EDIT_LIVE | EDIT_FONT | EDIT_SIZE, saved_enabled, MEIRYO, TEST_SIZE),
        )
        require(status == OK and (final_enabled, final_font, final_size) ==
                (saved_enabled, MEIRYO, TEST_SIZE),
                f"Combined edit did not persist the requested fields (status {status})")
        require(settings.patch(retry_revision, Edit(EDIT_FONT, 0, YU_MINCHO)) ==
                (CONFLICT, final_revision, final_enabled, final_font, final_size),
                "A stale edit did not return the current settings")

        fields = EDIT_INDICATOR | EDIT_MODES
        allowed = ALL_MODES & ~FULL_ASCII_MODE
        require(settings.patch(final_revision, Edit(EDIT_INDICATOR))[0] == INVALID_EDIT,
                "A V3 edit tried to update a V4 field")
        require(settings.patch_windows(
            final_revision, EditV4(EDIT_INDICATOR, mode_indicator=2),
        )[0] == INVALID_EDIT, "Invalid popup switch was accepted")
        require(settings.patch_windows(
            final_revision, EditV4(EDIT_MODES, enabled_input_modes=DIRECT_MODE),
        )[0] == INVALID_EDIT, "The last active mode could be disabled")
        windows_edit = EditV4(fields, mode_indicator=1, enabled_input_modes=allowed)
        require(settings.patch_windows(retry_revision, windows_edit) ==
                (CONFLICT, final_revision, 0, ALL_MODES),
                "Stale Windows appearance edit did not report a conflict")
        status, final_revision, indicator, modes = settings.patch_windows(
            final_revision, windows_edit,
        )
        require((status, indicator, modes) == (OK, 1, allowed),
                "Saving the popup choice and modes did not succeed")
        require(settings.read_settings() ==
                (OK, final_revision, final_enabled, final_font, final_size),
                "The new edit changed unrelated settings or broke the V3 API")
        require(settings.typefaces() ==
                (OK, final_revision, final_font, 0, -1, 0),
                "Old preferences did not preserve their automatic font defaults")
        require(settings.patch_typefaces(
            final_revision, ZEN_NEW, 600, BIZ_UD_GOTHIC, 900,
        )[0] == INVALID_EDIT, "Unsupported font weights were accepted")
        for icon, weight, candidate, candidate_weight in (
            (ZEN_NEW, 300, BIZ_UD_GOTHIC, 700),
            (BIZ_UD_GOTHIC, 700, ZEN_NEW, 900),
            (ZEN_ANTIQUE, 500, ZEN_ANTIQUE, 700),
        ):
            status, final_revision = settings.patch_typefaces(
                final_revision, icon, weight, candidate, candidate_weight,
            )
            require(status == OK and settings.typefaces() ==
                    (OK, final_revision, icon, weight, candidate, candidate_weight),
                    "Selected font families and weights did not round-trip")
        require(settings.read_settings() ==
                (OK, final_revision, final_enabled, YU_GOTHIC_MEDIUM, final_size),
                "The V3 ABI did not fall back safely for a new icon family")
        require(settings.underlines() == (OK, final_revision, 1, 1),
                "Existing profiles lost their original underline defaults")
        require(settings.underline_visibility() == (OK, final_revision, 1),
                "An existing profile should show underlines by default")
        require(settings.underline_weights() == (OK, final_revision, 0, 1),
                "Default underlines should be thin for hiragana and bold for other text")
        require(settings.underline_levels() == (OK, final_revision, 1, 10),
                "Legacy weights did not map to the endpoints")
        require(settings.underline_styles() == (OK, final_revision, 0, 1),
                "Default hiragana should be solid and manual focus emphasized")
        require(settings.input_width() == (OK, final_revision, 0, 0),
                "Default width should follow existing settings")
        require(settings.patch_input_width(final_revision, digits=2)[0] == INVALID_EDIT
                and settings.patch_input_width(final_revision, symbols=-1)[0] == INVALID_EDIT,
                "An invalid width option was accepted")
        width_before = final_revision
        status, final_revision, digits, symbols = settings.patch_input_width(
            width_before, digits=1,
        )
        require((status, digits, symbols) == (OK, 1, 0),
                "The digit switch must not change the symbols switch")
        require(settings.patch_input_width(width_before, symbols=1) ==
                (CONFLICT, final_revision, 1, 0),
                "A stale width edit did not return the current preferences")
        status, final_revision, digits, symbols = settings.patch_input_width(
            final_revision, symbols=1,
        )
        require((status, digits, symbols) == (OK, 1, 1),
                "The symbols switch must not change the digit switch")
        require(settings.patch_underline_styles(final_revision, dashed=2)[0] ==
                INVALID_EDIT, "An invalid hiragana line pattern was accepted")
        require(settings.patch_underline_styles(final_revision, emphasis=2)[0] ==
                INVALID_EDIT, "An invalid manual emphasis was accepted")
        status, final_revision = settings.patch_underline_styles(final_revision, dashed=1)
        require(status == OK and settings.underline_styles() == (OK, final_revision, 1, 1),
                "Making hiragana dashed also changed manual focus emphasis")
        status, final_revision = settings.patch_underline_styles(final_revision, emphasis=0)
        require(status == OK and settings.underline_styles() == (OK, final_revision, 1, 0),
                "Disabling manual focus emphasis also changed the line pattern")
        require(settings.patch_hiragana_weight(final_revision, 2)[0] == INVALID_EDIT,
                "Invalid hiragana underline weight was accepted")
        status, final_revision = settings.patch_hiragana_weight(final_revision, 1)
        require(status == OK and settings.underline_weights() == (OK, final_revision, 1, 1),
                "Changing hiragana weight altered the other weight")
        require(settings.patch_underlines(final_revision, 2, 0)[0] == INVALID_EDIT,
                "An invalid underline option was accepted")
        status, final_revision = settings.patch_underlines(final_revision, 0, 0)
        require(status == OK and settings.underlines() == (OK, final_revision, 0, 0),
                "Underline changes did not persist")
        require(settings.underline_weights() == (OK, final_revision, 1, 0),
                "An older settings client did not preserve the hiragana weight")
        require(settings.patch_underline_levels(final_revision, hiragana=0)[0] ==
                INVALID_EDIT and
                settings.patch_underline_levels(final_revision, other=11)[0] ==
                INVALID_EDIT, "An out-of-range level was accepted")
        for level in range(1, 11):
            status, final_revision, hira, other = settings.patch_underline_levels(
                final_revision, hiragana=level,
            )
            require((status, hira, other) == (OK, level, 1),
                    "A step did not round-trip independently")
        status, final_revision, hira, other = settings.patch_underline_levels(
            final_revision, hiragana=7, other=4,
        )
        require((status, hira, other) == (OK, 7, 4),
                "Both independently selected levels must round-trip")
        require(settings.patch_underline_visibility(final_revision, 2)[0] == INVALID_EDIT,
                "Invalid master underline setting was accepted")
        status, final_revision = settings.patch_underline_visibility(final_revision, 0)
        require(status == OK and settings.underline_visibility() == (OK, final_revision, 0)
                and settings.underlines() == (OK, final_revision, 0, 0)
                and settings.underline_styles() == (OK, final_revision, 1, 0),
                "Saving from an older API altered the separate underline settings")
        allowed &= ~(DIRECT_MODE | HALF_ASCII_MODE)
        status, final_revision, _, modes = settings.patch_windows(
            final_revision, EditV4(EDIT_MODES, enabled_input_modes=allowed),
        )
        require(status == OK and modes == allowed, "Could not disable both Half ASCII modes")
        require(settings.input_width() == (OK, final_revision, 1, 1),
                "An older settings client did not preserve the width overrides")
        require(settings.underline_levels() == (OK, final_revision, 7, 4),
                "An unrelated edit did not preserve both underline levels")
        dictionary_id = check_dictionary(settings, profile)

    with server(bundle) as process:
        loaded_revision, loaded_enabled = read_when_ready(settings, process)
        require(loaded_enabled == final_enabled, "Saved setting was lost on restart")
        require(settings.read_settings() ==
                (OK, loaded_revision, final_enabled, YU_GOTHIC_MEDIUM, final_size),
                "The saved font or size was lost on restart")
        require(settings.typefaces() ==
                (OK, loaded_revision, ZEN_ANTIQUE, 500, ZEN_ANTIQUE, 700),
                "Font settings did not survive restart")
        require(loaded_revision != final_revision, "Restart did not invalidate the old revision")
        require(settings.windows_settings() == (OK, loaded_revision, 1, allowed),
                "The popup choice or disabled mode did not survive restart")
        require(settings.underline_visibility() == (OK, loaded_revision, 0),
                "Underline visibility did not survive restart")
        require(settings.underline_weights() == (OK, loaded_revision, 1, 0),
                "Both script weights should survive restart")
        require(settings.underline_levels() == (OK, loaded_revision, 7, 4),
                "Both underline levels should survive restart")
        require(settings.underline_styles() == (OK, loaded_revision, 1, 0),
                "The line pattern and manual focus switch did not survive restart")
        require(settings.input_width() == (OK, loaded_revision, 1, 1),
                "The width overrides did not survive restart")
        status, _, _ = settings.save(final_revision, saved_enabled)
        require(status == CONFLICT,
                f"Revision from the previous server process did not report conflict (status {status})")
        check_backup(settings, bundle, profile, loaded_revision, loaded_enabled, allowed)
        status, saved, names, words = settings.dictionary(dictionary_id)
        require(status == DICT_OK and names == [(dictionary_id, "試験辞書")] and
                words == [(0, NOUN, "てすと", "変更後", "合成データ")],
                "Dictionary edit or rename did not survive restart")
        require(settings.edit_dictionary(DELETE_WORD, saved)[0] == DICT_OK,
                "Could not delete the word")
        status, empty, _, words = settings.dictionary(dictionary_id)
        require(status == DICT_OK and not words and empty.total_matches == 0,
                "Deleting the word did not leave an empty dictionary")
        require(settings.edit_dictionary(DELETE_DICT, empty)[0] == DICT_OK,
                "Could not delete the dictionary")
        require(not settings.dictionary()[2], "Deleted dictionary still available")
        db = profile / "user_dictionary.db"
        invalid = b"\x12\xff"
        db.write_bytes(invalid)
        require(settings.edit_dictionary(CREATE_DICT, name="再試行")[0] ==
                DICT_READ_FAILED and db.read_bytes() == invalid,
                "Corrupt data was replaced while making a new dictionary")

    print("SUMI_SETTINGS_PREVIEW=PASS (settings, typefaces, underlines, backup, dictionary, restart)")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bazel-bin", type=Path, default=Path("src/bazel-bin"))
    parser.add_argument("--check-bundle", type=Path, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if sys.platform != "win32":
        parser.error("Run on Windows with Python of the same architecture as the DLL")
    if args.check_bundle:
        try:
            check(args.check_bundle.resolve())
        except (OSError, RuntimeError) as error:
            parser.exit(1, f"Settings preview check failed: {error}\n")
        return 0

    build = args.bazel_bin / "win32" / "sumi_settings"
    output = Path(__file__).resolve().parents[1] / "out" / "sumi-settings"
    output.mkdir(parents=True, exist_ok=True)
    # Run ctypes in a child so the DLL is unmapped before deleting the bundle.
    with tempfile.TemporaryDirectory(prefix="smoke-", dir=output) as staging:
        bundle = Path(staging)
        shutil.copyfile(build / "settings_preview_server.exe", bundle / SERVER_NAME)
        shutil.copyfile(build / "settings_backend.dll", bundle / BACKEND_NAME)
        return subprocess.run(
            [sys.executable, str(Path(__file__).resolve()), "--check-bundle", staging],
            check=False,
        ).returncode


if __name__ == "__main__":
    sys.exit(main())
