"""ROM patches (IPS, UPS, BPS, xdelta): applied, checked against their checksums, and put in place of a game's
ROM or beside it as a new game. The patches are made here, to each format's rules."""

import random
import shutil
import subprocess
import zlib

import pytest

from backend.rom_patch import PatchError, apply_patch


def _crc(b):
    return (zlib.crc32(b) & 0xFFFFFFFF).to_bytes(4, 'little')


def _number(n):
    out = bytearray()
    while True:
        x = n & 0x7F
        n >>= 7
        if n == 0:
            out.append(0x80 | x)
            return bytes(out)
        out.append(x)
        n -= 1


def ips(changes, truncate=None):
    body = b''.join(off.to_bytes(3, 'big') + len(data).to_bytes(2, 'big') + data for off, data in changes)
    return b'PATCH' + body + b'EOF' + (truncate.to_bytes(3, 'big') if truncate is not None else b'')


def ups(source, target):
    body, at, last = bytearray(), 0, 0
    while at < len(target):
        s = source[at] if at < len(source) else 0
        if s == target[at]:
            at += 1
            continue
        body += _number(at - last)
        while at < len(target) and (source[at] if at < len(source) else 0) != target[at]:
            body.append((source[at] if at < len(source) else 0) ^ target[at])
            at += 1
        body.append(0)
        at += 1
        last = at
    patch = b'UPS1' + _number(len(source)) + _number(len(target)) + bytes(body) + _crc(source) + _crc(target)
    return patch + _crc(patch)


def bps(source, target):
    # Source reads where they match, target reads where they don't, and a target copy for a repeated run
    body, at = bytearray(), 0
    while at < len(target):
        same = at < len(source) and source[at] == target[at]
        end = at
        while end < len(target) and (end < len(source) and source[end] == target[end]) == same:
            end += 1
        body += _number(((end - at - 1) << 2) | (0 if same else 1))
        if not same:
            body += target[at:end]
        at = end
    patch = b'BPS1' + _number(len(source)) + _number(len(target)) + _number(0) + bytes(body) + _crc(source) + _crc(target)
    return patch + _crc(patch)


ROM = bytes(range(256)) * 8          # 2 KB


def test_ips_is_applied_and_can_grow_or_cut_the_rom():
    patched, notes = apply_patch(ROM, ips([(10, b'HACK'), (2050, b'MORE')]))
    assert patched[10:14] == b'HACK' and patched[2050:2054] == b'MORE' and len(patched) == 2054
    rle = b'PATCH' + (5).to_bytes(3, 'big') + b'\0\0' + (3).to_bytes(2, 'big') + b'Z' + b'EOF'
    assert apply_patch(ROM, rle)[0][5:8] == b'ZZZ'
    assert len(apply_patch(ROM, ips([(0, b'X')], truncate=1024))[0]) == 1024
    assert any('no checksums' in n for n in notes)


@pytest.mark.parametrize('make', [ups, bps])
def test_ups_and_bps_are_applied_and_checked(make):
    target = bytearray(ROM)
    target[100:110] = b'TRANSLATED'
    target += b'EXTRA DATA'
    patched, notes = apply_patch(ROM, make(ROM, bytes(target)))
    assert patched == bytes(target) and any('checked' in n for n in notes)
    with pytest.raises(PatchError, match='different ROM'):
        apply_patch(ROM[:-1] + b'?', make(ROM, bytes(target)))
    damaged = bytearray(make(ROM, bytes(target)))
    damaged[6] ^= 0xFF
    with pytest.raises(PatchError, match='damaged'):
        apply_patch(ROM, bytes(damaged))


def test_an_snes_rom_with_a_copier_header_is_patched_without_it():
    target = ROM[:500] + b'!' + ROM[501:]
    patched, notes = apply_patch(b'\0' * 512 + ROM, bps(ROM, target))
    assert patched == target and any('header' in n for n in notes)


def test_not_a_patch():
    with pytest.raises(PatchError):
        apply_patch(ROM, b'just some file')


def _upload(client, name, data):
    started = client.post("/api/uploads", json={"name": name, "size": len(data), "key": f"patch|{name}|{len(data)}"}).get_json()
    client.put(f"/api/uploads/{started['id']}?offset=0", data=data, headers={"Content-Type": "application/octet-stream"})
    return started["id"]


def test_a_patch_makes_a_new_game_or_replaces_the_rom(client, root):
    base = root / "roms" / "gba" / "Base Game.gba"
    base.write_bytes(ROM)
    hacked = ROM[:64] + b'EMERALD CREST' + ROM[77:]

    made = client.post("/api/systems/gba/patch-rom", json={"rom": "Base Game.gba", "upload": _upload(client, "Base Hack v1.bps", bps(ROM, hacked)),
                                                          "as": "new", "name": "Base Hack", "version": "1.0"}).get_json()
    assert made["success"] and made["rom"] == "Base Hack.gba", made
    assert (root / "roms" / "gba" / "Base Hack.gba").read_bytes() == hacked and base.read_bytes() == ROM   # the base game stays
    assert made["version"] == "1.0" and made["patched_from"] == {"rom": "Base Game.gba", "patch": "Base Hack v1.bps"}
    assert made["crc32"] == f"{zlib.crc32(hacked) & 0xFFFFFFFF:08x}"
    listed = {g["path"].lstrip("./"): g for g in client.get("/api/systems/gba/games").get_json()["games"]}
    assert listed["Base Hack.gba"]["name"] == "Base Hack" and listed["Base Hack.gba"]["rom_version"] == "1.0"

    # The hack's next version, over the first
    v2 = hacked[:200] + b'V2' + hacked[202:]
    swapped = client.post("/api/systems/gba/patch-rom", json={"rom": "Base Hack.gba", "upload": _upload(client, "Base Hack v1-to-v2.ups", ups(hacked, v2)),
                                                             "as": "replace", "version": "2.0"}).get_json()
    assert swapped["success"] and swapped["rom"] == "Base Hack.gba"
    assert (root / "roms" / "gba" / "Base Hack.gba").read_bytes() == v2
    assert (root / "data" / swapped["kept"]).read_bytes() == hacked
    assert swapped["history"][0]["version"] == "1.0" and swapped["history"][0]["then_patched_with"] == "Base Hack v1-to-v2.ups"

    # (where a new game came from is kept even with no version noted)
    plain = client.post("/api/systems/gba/patch-rom", json={"rom": "Base Game.gba", "upload": _upload(client, "Plain.ips", ips([(0, b'P')])), "as": "new", "name": "Plain Hack"}).get_json()
    assert plain["patched_from"]["patch"] == "Plain.ips"

    wrong = client.post("/api/systems/gba/patch-rom", json={"rom": "Base Game.gba", "upload": _upload(client, "Other.bps", bps(b'x' * 2048, b'y' * 2048)), "as": "replace"}).get_json()
    assert not wrong["success"] and "different ROM" in wrong["error"] and base.read_bytes() == ROM


def test_bps_copies_from_the_rom_and_from_its_own_result():
    # The result: 10 bytes of the ROM from offset 100, then "AB" repeated by copying itself (overlapping)
    target = ROM[100:110] + b'AB' * 5
    body = (_number(((10 - 1) << 2) | 2) + _number(100 << 1)              # SourceCopy 10 from +100
            + _number(((2 - 1) << 2) | 1) + b'AB'                          # TargetRead "AB"
            + _number(((8 - 1) << 2) | 3) + _number(10 << 1))              # TargetCopy 8 from result offset 10
    patch = b'BPS1' + _number(len(ROM)) + _number(len(target)) + _number(0) + body + _crc(ROM) + _crc(target)
    assert apply_patch(ROM, patch + _crc(patch))[0] == target


def test_a_patch_that_changes_nothing_is_refused(client, root):
    (root / "roms" / "gba" / "Same Game.gba").write_bytes(ROM)
    same = client.post("/api/systems/gba/patch-rom", json={"rom": "Same Game.gba", "upload": _upload(client, "Nothing.ips", ips([(1, ROM[1:2])])),
                                                          "as": "new", "name": "Same Again"}).get_json()
    assert not same["success"] and "changes nothing" in same["error"]
    assert not (root / "roms" / "gba" / "Same Again.gba").exists()


def test_the_uploaded_patch_is_gone_once_tried(client, root):
    (root / "roms" / "gba" / "Tidy Game.gba").write_bytes(ROM)
    pending = lambda: [u["name"] for u in client.get("/api/import/pending").get_json()["uploads"]]
    refused = client.post("/api/systems/gba/patch-rom", json={"rom": "Tidy Game.gba", "upload": _upload(client, "Wrong.bps", bps(b"x" * 2048, b"y" * 2048)), "as": "new", "name": "Tidy Hack"}).get_json()
    assert not refused["success"] and "Wrong.bps" not in pending()                  # refused: not left among the uploads
    done = client.post("/api/systems/gba/patch-rom", json={"rom": "Tidy Game.gba", "upload": _upload(client, "Right.ips", ips([(0, b"T")])), "as": "new", "name": "Tidy Hack"}).get_json()
    assert done["success"] and "Right.ips" not in pending()


# xdelta patches: made with the xdelta3 program itself, as translators make them
needs_xdelta3 = pytest.mark.skipif(not shutil.which('xdelta3'), reason='xdelta3 is not installed')


def xdelta(tmp_path, source, target, *options, source_name='Base Game (USA).nds'):
    (tmp_path / source_name).write_bytes(source)
    (tmp_path / 'target').write_bytes(target)
    subprocess.run(['xdelta3', '-e', '-f', *options, '-s', str(tmp_path / source_name), str(tmp_path / 'target'), str(tmp_path / 'patch')], check=True)
    return (tmp_path / 'patch').read_bytes()


BIG = bytes(random.Random(7).randbytes(3 * 1024 * 1024))     # several of xdelta3's windows' worth


@needs_xdelta3
@pytest.mark.parametrize('options', [(), ('-S', 'djw'), ('-S', 'lzma'), ('-9',)])
def test_xdelta_is_applied_and_checked(tmp_path, options):
    target = BIG[:1000] + b'TRANSLATED' * 50 + BIG[1500:] + b'EXTRA'
    patched, notes = apply_patch(BIG, xdelta(tmp_path, BIG, target, *options))
    assert patched == target and notes[0] == 'xdelta patch' and any('checked' in n for n in notes)


@needs_xdelta3
def test_xdelta_for_another_rom_is_refused_naming_the_rom_it_was_made_from(tmp_path):
    patch = xdelta(tmp_path, BIG, BIG[:2000] + b'NEW' + BIG[2003:])
    other = BIG[:5000] + b'?' + BIG[5001:]
    with pytest.raises(PatchError, match=r'different ROM.*Base Game \(USA\)\.nds'):
        apply_patch(other, patch)
    with pytest.raises(PatchError, match='different ROM'):          # a trimmed copy too
        apply_patch(BIG[:len(BIG) // 2], patch)


@needs_xdelta3
def test_xdelta_without_checksums_says_so(tmp_path):
    target = BIG[:10] + b'HACK' + BIG[14:]
    patched, notes = apply_patch(BIG, xdelta(tmp_path, BIG, target, '-n'))
    assert patched == target and any('no checksums' in n for n in notes)


@needs_xdelta3
def test_an_snes_rom_with_a_copier_header_takes_an_xdelta_patch_too(tmp_path):
    target = BIG[:500] + b'!' + BIG[501:]
    patched, notes = apply_patch(b'\0' * 512 + BIG, xdelta(tmp_path, BIG, target))
    assert patched == target and any('header' in n for n in notes)


def test_xdelta_without_the_program_says_so(monkeypatch):
    monkeypatch.setattr(shutil, 'which', lambda name: None)
    with pytest.raises(PatchError, match='xdelta3 program'):
        apply_patch(ROM, b'\xd6\xc3\xc4\x00\x00\x00')


@needs_xdelta3
def test_an_xdelta_translation_makes_a_new_game(client, root, tmp_path):
    (root / "roms" / "gba" / "Base Game.gba").write_bytes(BIG)
    translated = BIG[:4096] + 'ようこそ'.encode() * 100 + BIG[5296:]
    made = client.post("/api/systems/gba/patch-rom", json={"rom": "Base Game.gba", "upload": _upload(client, "Base Game English.xdelta", xdelta(tmp_path, BIG, translated)),
                                                          "as": "new", "name": "Base Game (English)"}).get_json()
    assert made["success"] and made["rom"] == "Base Game (English).gba", made
    assert (root / "roms" / "gba" / "Base Game (English).gba").read_bytes() == translated
    assert made["patched_from"] == {"rom": "Base Game.gba", "patch": "Base Game English.xdelta"}


def _disc(root, name, tracks):
    folder = root / "roms" / "psx"
    sheet = ''.join(f'FILE "{name} (Track {i}).bin" BINARY\n  TRACK {i:02d} {"MODE2/2352" if i == 1 else "AUDIO"}\n    INDEX 01 00:00:00\n'
                    for i in range(1, len(tracks) + 1))
    (folder / f"{name}.cue").write_text(sheet)
    for i, data in enumerate(tracks, 1):
        (folder / f"{name} (Track {i}).bin").write_bytes(data)
    return folder


def test_a_disc_takes_a_patch_on_its_data_track_as_a_new_disc(client, root):
    data, audio = ROM * 4, b'\x07' * 4096
    folder = _disc(root, "Patch Disc", [data, audio])
    translated = data[:300] + b'HELLO' + data[305:]
    made = client.post("/api/systems/psx/patch-rom", json={"rom": "Patch Disc.cue", "upload": _upload(client, "English.bps", bps(data, translated)),
                                                          "as": "new", "name": "Patch Disc (English)"}).get_json()
    assert made["success"] and made["rom"] == "Patch Disc (English).cue" and made["track"] == "Patch Disc (Track 1).bin", made
    assert (folder / "Patch Disc (English) (Track 1).bin").read_bytes() == translated
    assert (folder / "Patch Disc (English) (Track 2).bin").read_bytes() == audio          # the other tracks copied
    assert (folder / "Patch Disc (Track 1).bin").read_bytes() == data                     # the disc it came from as it was
    sheet = (folder / "Patch Disc (English).cue").read_text()
    assert 'FILE "Patch Disc (English) (Track 1).bin" BINARY' in sheet and 'FILE "Patch Disc (English) (Track 2).bin" BINARY' in sheet
    assert "TRACK 02 AUDIO" in sheet
    files = [f["name"] for f in client.get("/api/systems/psx/rom-files?rom=Patch%20Disc%20(English).cue").get_json()["files"]]
    assert files == ["Patch Disc (English).cue", "Patch Disc (English) (Track 1).bin", "Patch Disc (English) (Track 2).bin"]   # in the .cue's order
    listed = [g["path"].lstrip("./") for g in client.get("/api/systems/psx/games").get_json()["games"]]
    assert "Patch Disc (English).cue" in listed and not any("(English) (Track" in p for p in listed)   # one game, not its tracks

    again = client.post("/api/systems/psx/patch-rom", json={"rom": "Patch Disc.cue", "upload": _upload(client, "English.bps", bps(data, translated)),
                                                           "as": "new", "name": "Patch Disc (English)"})
    assert again.status_code == 409


def test_a_disc_track_patched_in_place_keeps_the_old_one(client, root):
    data, audio = ROM * 2, b'\x08' * 2048
    folder = _disc(root, "Fixed Disc", [data, audio])
    loud = audio[:10] + b'LOUDER' + audio[16:]
    done = client.post("/api/systems/psx/patch-rom", json={"rom": "Fixed Disc.cue", "track": "Fixed Disc (Track 2).bin", "version": "1.1",
                                                          "upload": _upload(client, "Audio fix.ips", ips([(10, b'LOUDER')])), "as": "replace"}).get_json()
    assert done["success"] and done["rom"] == "Fixed Disc.cue" and done["track"] == "Fixed Disc (Track 2).bin", done
    assert (folder / "Fixed Disc (Track 2).bin").read_bytes() == loud and (folder / "Fixed Disc (Track 1).bin").read_bytes() == data
    assert (root / "data" / done["kept"]).read_bytes() == audio
    record = client.get("/api/systems/psx/rom-version?rom=Fixed%20Disc.cue").get_json()
    assert record["version"] == "1.1" and record["history"][0]["then_patched_with"] == "Audio fix.ips"

    stray = client.post("/api/systems/psx/patch-rom", json={"rom": "Fixed Disc.cue", "track": "../../gba/Base Game.gba",
                                                           "upload": _upload(client, "Stray.ips", ips([(0, b'X')])), "as": "replace"})
    assert stray.status_code == 400 and "track files" in stray.get_json()["error"]


def test_a_list_of_discs_still_takes_no_patch(client, root):
    (root / "roms" / "psx" / "Two Discs.m3u").write_text("Disc Game.cue\n")
    refused = client.post("/api/systems/psx/patch-rom", json={"rom": "Two Discs.m3u", "upload": _upload(client, "Any.ips", ips([(0, b'X')])), "as": "new", "name": "X"})
    assert refused.status_code == 400 and "list of discs" in refused.get_json()["error"]
    (root / "roms" / "psx" / "Two Discs.m3u").unlink()
