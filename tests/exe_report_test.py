"""tools/exe_report.py on synthetic executables: no game file and no console key is used or kept here.

A test executable is made by this file (an XEX2 header, a small PE image with a few sections, basic compression,
and encryption with a key chosen for the run), so what the tool reads is known to the byte. The AES that makes it
is written again here, from the algorithm, and the tool's decryption and this encryption are both held to the
FIPS 197 and NIST SP 800-38A test vectors.

    python3 -B tests/exe_report_test.py
"""
import functools
import hashlib
import importlib.util
import os
import random
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("exe_report", ROOT / "tools/exe_report.py")
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)

KEY_VARIABLES = ("XEX_RETAIL_KEY", "XEX_RETAIL_KEY_FILE", "XENON_RECOMP")


# ---- AES-128 encryption, byte by byte (the tool only decrypts) ------------------------------------------

def xtime(a):
    return ((a << 1) ^ 0x11B) & 0xFF if a & 0x80 else a << 1


def key_schedule(key):
    words = [list(key[i:i + 4]) for i in range(0, 16, 4)]
    rcon = 1
    for i in range(4, 44):
        t = list(words[i - 1])
        if i % 4 == 0:
            t = [tool.SBOX[b] for b in t[1:] + t[:1]]
            t[0] ^= rcon
            rcon = xtime(rcon)
        words.append([a ^ b for a, b in zip(words[i - 4], t)])
    return [bytes(sum(words[4 * r:4 * r + 4], [])) for r in range(11)]


def encrypt_block(schedule, block):
    state = [b ^ k for b, k in zip(block, schedule[0])]
    for r in range(1, 11):
        state = [tool.SBOX[b] for b in state]
        # ShiftRows: the state is column-major, and row i is rotated left by i.
        state = [state[4 * ((c + i) % 4) + i] for c in range(4) for i in range(4)]
        if r < 10:
            mixed = []
            for c in range(4):
                a = state[c * 4:c * 4 + 4]
                mixed += [xtime(a[0]) ^ xtime(a[1]) ^ a[1] ^ a[2] ^ a[3],
                          a[0] ^ xtime(a[1]) ^ xtime(a[2]) ^ a[2] ^ a[3],
                          a[0] ^ a[1] ^ xtime(a[2]) ^ xtime(a[3]) ^ a[3],
                          xtime(a[0]) ^ a[0] ^ a[1] ^ a[2] ^ xtime(a[3])]
            state = mixed
        state = [b ^ k for b, k in zip(state, schedule[r])]
    return bytes(state)


def cbc_encrypt(key, data, iv=bytes(16)):
    schedule = key_schedule(key)
    out, previous = [], iv
    for at in range(0, len(data), 16):
        previous = encrypt_block(schedule, bytes(a ^ b for a, b in zip(data[at:at + 16], previous)))
        out.append(previous)
    return b"".join(out)


class AesTest(unittest.TestCase):
    def test_fips_197_vector_both_ways(self):
        key = bytes(range(16))
        plain = bytes.fromhex("00112233445566778899aabbccddeeff")
        cipher = bytes.fromhex("69c4e0d86a7b0430d8cdb78070b4c55a")
        self.assertEqual(cbc_encrypt(key, plain), cipher)
        self.assertEqual(tool.cbc_decrypt(key, cipher), plain)

    def test_nist_cbc_vector(self):
        # SP 800-38A F.2.1 and F.2.2, CBC-AES128
        key = bytes.fromhex("2b7e151628aed2a6abf7158809cf4f3c")
        iv = bytes.fromhex("000102030405060708090a0b0c0d0e0f")
        plain = bytes.fromhex("6bc1bee22e409f96e93d7e117393172a" "ae2d8a571e03ac9c9eb76fac45af8e51"
                              "30c81c46a35ce411e5fbc1191a0a52ef" "f69f2445df4f9b17ad2b417be66c3710")
        cipher = bytes.fromhex("7649abac8119b246cee98e9b12e9197d" "5086cb9b507219ee95db113a917678b2"
                               "73bed6b8e3c1743b7116e69e22229516" "3ff1caa1681fac09120eca307586e1a7")
        self.assertEqual(cbc_encrypt(key, plain, iv), cipher)
        self.assertEqual(tool.cbc_decrypt(key, cipher, iv), plain)

    def test_chaining_holds_across_chunks(self):
        key = random.Random(1).randbytes(16)
        plain = random.Random(2).randbytes(16 * 37)
        cipher = cbc_encrypt(key, plain)
        saved, tool.CHUNK = tool.CHUNK, 48          # three blocks at a time: the chain must go on between them
        try:
            self.assertEqual(tool.cbc_decrypt(key, cipher), plain)
        finally:
            tool.CHUNK = saved

    def test_it_takes_only_whole_blocks(self):
        with self.assertRaises(ValueError):
            tool.cbc_decrypt(bytes(16), bytes(17))
        with self.assertRaises(ValueError):
            tool.cbc_decrypt(bytes(15), bytes(16))


# ---- a synthetic executable ------------------------------------------------------------------------------

BASE = 0x82000000
SIZE = 0x2000
RETAIL = random.Random(20261205).randbytes(16)          # made up for the run: not the console's
SECTIONS = [(".rdata", 0x400, 0x400, 0x40000040), (".text", 0x800, 0x800, 0x60000020),
            (".data", 0x1000, 0x400, 0xC0000040), (".tls", 0x1400, 0x30, 0xC0000040)]
RELOC = 0x1800


def body(seed, size):
    return random.Random(seed).randbytes(size)


def make_image(seed=1, text_seed=None, data_seed=None, reloc_size=0x1000):
    """A PE image of 0x2000 bytes: headers, .rdata, .text (code), .data (half of it zeros), .tls (zeros) and a
    .reloc whose size, by default, reaches past the end of the image, as the real ones do."""
    sections = SECTIONS + [(".reloc", RELOC, reloc_size, 0x42000040)]
    image = bytearray(SIZE)
    image[0:2] = b"MZ"
    struct.pack_into("<I", image, 0x3C, 0x80)
    image[0x80:0x84] = b"PE\0\0"
    optional = 0xE0
    struct.pack_into("<HHIIIHH", image, 0x84, 0x1F2, len(sections), 0, 0, 0, optional, 0x102)
    struct.pack_into("<I", image, 0x80 + 24 + 28, BASE)
    for i, (name, rva, size, characteristics) in enumerate(sections):
        at = 0x80 + 24 + optional + i * 40
        image[at:at + 8] = name.encode().ljust(8, b"\0")
        struct.pack_into("<II", image, at + 8, size, rva)
        struct.pack_into("<I", image, at + 36, characteristics)
    image[0x400:0x800] = body(seed, 0x400)
    image[0x800:0x1000] = body(text_seed or seed + 100, 0x800)
    image[0x1000:0x1200] = body(data_seed or seed + 200, 0x200)         # the rest of .data is zeros
    image[RELOC:RELOC + 0x200] = body(seed + 300, 0x200)
    return bytes(image)


@functools.lru_cache(maxsize=None)
def make_xex(image, encryption=1, compression=1, media=0x12345678, version=7, base_version=7, title=0x415608CB,
             region=0xFFFFFFFF, session=bytes(range(16, 32)), pe_name="test_ship.exe", disc=(1, 1)):
    """An XEX2 file of the layout runtime/install/xex.cpp reads, with `image` as its payload."""
    blocks = []
    if compression == 1:
        # runs of data and of zeros, as a basic-compressed image keeps them: two of each
        assert image[0x1200:RELOC] == bytes(RELOC - 0x1200) and image[RELOC + 0x200:] == bytes(SIZE - RELOC - 0x200)
        blocks = [(0x1200, RELOC - 0x1200), (0x200, SIZE - RELOC - 0x200)]
        payload = image[:0x1200] + image[RELOC:RELOC + 0x200]
    else:
        payload = image
    if encryption == 1:
        payload = cbc_encrypt(session, payload + bytes((-len(payload)) % 16))
    file_key = cbc_encrypt(RETAIL, session) if encryption == 1 else bytes(16)
    format_info = struct.pack(">IHH", 8 + 8 * len(blocks), encryption, compression) + b"".join(
        struct.pack(">II", *b) for b in blocks)
    execution = struct.pack(">IIII", media, version, base_version, title) + bytes([0, 0, disc[0], disc[1]])
    ratings = b"\x08\x0e\x0e".ljust(64, b"\xff")
    names = struct.pack(">I", 4 + len(pe_name) + 1) + pe_name.encode() + b"\0"
    resource = struct.pack(">I", 4 + 16) + f"{title:08X}".encode() + struct.pack(">II", BASE + 0x400, 0x100)
    # (key, value that sits in the directory, or None and the bytes that are kept after it)
    entries = [(tool.RESOURCE_INFO, None, resource), (tool.FILE_FORMAT_INFO, None, format_info),
               (tool.ENTRY_POINT, BASE + 0x800, None), (tool.ORIGINAL_PE_NAME, None, names),
               (tool.EXECUTION_INFO, None, execution), (tool.GAME_RATINGS, None, ratings)]
    directory = 0x18 + len(entries) * 8
    packed, table = b"", []
    for key, value, data in entries:
        if data is None:
            table.append((key, value))
        else:
            table.append((key, directory + len(packed)))
            packed += data
    security_at = (directory + len(packed) + 15) & ~15
    security = bytearray(0x200)
    struct.pack_into(">II", security, 0, len(security), len(image))
    struct.pack_into(">I", security, 272, BASE)
    security[336:352] = file_key
    struct.pack_into(">II", security, 376, region, 0x4)
    header_size = (security_at + len(security) + 0xFFF) & ~0xFFF
    head = bytearray(header_size)
    head[0:4] = b"XEX2"
    struct.pack_into(">IIIII", head, 4, 1, header_size, 0, security_at, len(table))
    for i, (key, value) in enumerate(table):
        struct.pack_into(">II", head, 0x18 + i * 8, key, value)
    head[directory:directory + len(packed)] = packed
    head[security_at:security_at + len(security)] = security
    return bytes(head) + payload


def make_patch(source=16, target=4368):
    """What a delta patch (.xexp) starts with: module flags with the patch bits, compression 3, and the descriptor."""
    descriptor = struct.pack(">III", 0x40, target, source) + bytes(0x14 + 0x10 + 28)
    format_info = struct.pack(">IHH", 8, 1, 3)
    directory = 0x18 + 16
    head = bytearray(0x1000)
    head[0:4] = b"XEX2"
    struct.pack_into(">IIIII", head, 4, 0x50, 0x1000, 0, 0x400, 2)
    struct.pack_into(">II", head, 0x18, tool.FILE_FORMAT_INFO, directory)
    struct.pack_into(">II", head, 0x20, tool.DELTA_PATCH, directory + len(format_info))
    head[directory:directory + len(format_info)] = format_info
    head[directory + len(format_info):directory + len(format_info) + len(descriptor)] = descriptor
    struct.pack_into(">I", head, 0x400 + 376, 0x00FF0000)
    return bytes(head)


def make_package(content=0x7000, title=0x415608CB, media=0x1234ABCD, version=3, base=2, name="Test Title"):
    """The head of a LIVE package (tools/stfs.py's header): content type 0x7000 is Games on Demand."""
    head = bytearray(0x2000)
    head[0:4] = b"LIVE"
    struct.pack_into(">I", head, 0x344, content)
    struct.pack_into(">IIII", head, 0x354, media, version, base, title)
    head[0x411:0x411 + 2 * len(name)] = name.encode("utf-16-be")
    return bytes(head)


def source_of(label, data):
    return tool.Source(label, len(data), hashlib.sha256(data).hexdigest(), data)


def read(data, key=RETAIL, label="default.xex"):
    return tool.Executable(source_of(label, data), key, lambda text: None)


def report(data, key=RETAIL, label="default.xex"):
    return "\n".join(tool.report_lines(read(data, key, label)))


class HeaderTest(unittest.TestCase):
    def test_the_header_is_read_without_any_key(self):
        e = read(make_xex(make_image()), key=None)
        x = e.xex
        self.assertEqual((x.title_id, x.media_id, x.version, x.base_version), (0x415608CB, 0x12345678, 7, 7))
        self.assertEqual((x.encryption, x.compression, x.region, x.disc, x.discs), (1, 1, 0xFFFFFFFF, 1, 1))
        self.assertEqual((x.pe_name(), x.entry_point(), x.ratings()), ("test_ship.exe", BASE + 0x800, "080E0E"))
        self.assertEqual(x.resources(), [("415608CB", BASE + 0x400, 0x100)])
        self.assertIsNone(e.image)
        self.assertIn("retail key was not found", e.unread)
        text = "\n".join(tool.report_lines(e))
        self.assertIn("title id   415608CB (Call of Duty: Modern Warfare 3)", text)
        self.assertIn("media id   12345678", text)
        self.assertIn("version    7 (0.0.0.7), base version 7, disc 1 of 1", text)
        self.assertIn("not read   the image and its sections: the retail key was not found", text)
        self.assertNotIn("sections   ", text)

    def test_region_and_version_are_written_out(self):
        self.assertEqual(tool.region_text(0xFFFFFFFF), "FFFFFFFF (all)")
        self.assertEqual(tool.region_text(0x00FF00FF), "00FF00FF (NTSC-U, PAL)")
        self.assertEqual(tool.region_text(0x000001FF), "000001FF (NTSC-U, NTSC-J 01)")
        self.assertEqual(tool.version_text(4368), "4368 (0.0.17.16)")
        self.assertEqual(tool.version_text(2053), "2053 (0.0.8.5)")

    def test_a_patch_is_told_from_an_executable(self):
        e = read(make_patch(), key=None, label="default_mp.xexp")
        self.assertEqual(e.xex.patch, (16, 4368))
        text = "\n".join(tool.report_lines(e))
        self.assertIn("a delta patch for version 16 (0.0.0.16), which makes version 4368 (0.0.17.16)", text)
        self.assertIn("00FF0000 (PAL)", text)
        self.assertIn("not read   this is a delta patch", text)

    def test_what_is_not_an_xex_is_said(self):
        for data, said in ((b"MZ" + bytes(100), "a PE executable"), (b"XEX1" + bytes(100), "an XEX1 file"),
                           (b"\x01\x02\x03\x04rest", "not an XEX2 file (it starts with 01020304)"),
                           (b"XEX2" + bytes(8), "cut short or damaged"), (b"", "it starts with nothing")):
            self.assertIn(said, report(data, key=None))

    def test_a_games_on_demand_header_and_a_title_update_are_named(self):
        god = report(make_package(0x7000), key=None, label="HEADER")
        self.assertIn("LIVE, content type 00007000 (Games on Demand), title id 415608CB (Call of Duty: Modern Warfare 3)", god)
        self.assertIn("media id 1234ABCD, version 3, base version 2, \"Test Title\"", god)
        self.assertIn("the game is in the .data folder beside it", god)
        update = report(make_package(0xB0000, title=0x41560914), key=None)
        self.assertIn("(title update)", update)
        self.assertIn("a title update: the patch files inside it", update)

    def test_a_name_that_is_not_ascii_does_not_break_a_console(self):
        text = report(make_package(name="\u4f7f\u547d\u53ec\u5524"), key=None)
        text.encode("ascii")
        self.assertIn("\\u4f7f", text)


class ImageTest(unittest.TestCase):
    def test_the_image_and_its_sections_come_out_as_made(self):
        image = make_image()
        e = read(make_xex(image))
        self.assertEqual(e.image, image)
        self.assertEqual(e.image_sha256, hashlib.sha256(image).hexdigest())
        by_name = {row[0]: row for row in e.sections}
        self.assertEqual(list(by_name), ["(headers)", ".rdata", ".text", ".data", ".tls", ".reloc"])
        self.assertEqual(by_name["(headers)"][:3], ("(headers)", BASE, 0x400))
        for name, rva, size, _ in SECTIONS:
            row = by_name[name]
            self.assertEqual((row[1], row[2]), (BASE + rva, size))
            self.assertEqual(row[4], hashlib.sha256(image[rva:rva + size]).hexdigest()[:16])
        self.assertEqual(by_name[".text"][3], "code")
        self.assertEqual(by_name[".tls"][3], "zeros")
        self.assertEqual(by_name[".data"][3], "")              # half of it is zeros, half is not
        self.assertEqual(by_name[".rdata"][3], "")

    def test_a_section_the_image_ends_inside_counts_as_far_as_it_goes(self):
        reloc = [row for row in read(make_xex(make_image())).sections if row[0] == ".reloc"][0]
        self.assertEqual(reloc[2], SIZE - RELOC)
        reloc = [row for row in read(make_xex(make_image(reloc_size=0x200))).sections if row[0] == ".reloc"][0]
        self.assertEqual(reloc[2], 0x200)

    def test_without_encryption_or_compression_no_key_is_needed(self):
        image = make_image()
        e = read(make_xex(image, encryption=0, compression=0), key=None)
        self.assertEqual(e.image, image)
        self.assertIn("encryption none, compression none", "\n".join(tool.report_lines(e)))

    def test_an_image_without_encryption_but_with_blocks_is_unpacked(self):
        image = make_image()
        self.assertEqual(read(make_xex(image, encryption=0), key=None).image, image)

    def test_a_wrong_key_is_said_and_nothing_made_up_is_reported(self):
        e = read(make_xex(make_image()), key=bytes(16))
        self.assertIsNone(e.image)
        self.assertIn("did not decrypt to an executable", e.unread)
        self.assertEqual(e.sections, [])
        self.assertIsNone(e.image_sha256)

    def test_compression_the_tool_does_not_unpack_is_said(self):
        e = read(make_xex(make_image(), encryption=0, compression=2), key=None)
        self.assertIsNone(e.image)
        self.assertIn("compression normal (LZX), which this tool does not unpack", e.unread)
        self.assertIn("not read   the image and its sections: compression normal (LZX)", "\n".join(tool.report_lines(e)))

    def test_a_file_shorter_than_its_blocks_say_is_refused_not_guessed(self):
        e = read(make_xex(make_image(), encryption=0)[:-0x1000], key=None)
        self.assertIsNone(e.image)
        self.assertIn("shorter than its compression blocks say", e.unread)


class KeyTest(unittest.TestCase):
    def setUp(self):
        self.saved = {k: os.environ.pop(k, None) for k in KEY_VARIABLES}

    def tearDown(self):
        for k, v in self.saved.items():
            os.environ.pop(k, None)
            if v is not None:
                os.environ[k] = v

    def test_the_key_comes_from_the_environment_or_a_file(self):
        os.environ["XEX_RETAIL_KEY"] = RETAIL.hex()
        self.assertEqual(tool.retail_key(), RETAIL)
        os.environ["XEX_RETAIL_KEY"] = "0x" + ", 0x".join(f"{b:02x}" for b in RETAIL)
        self.assertEqual(tool.retail_key(), RETAIL)
        os.environ.pop("XEX_RETAIL_KEY")
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, "key.txt")
            path.write_text("{" + ", ".join(f"0x{b:02X}" for b in RETAIL) + "}\n")
            os.environ["XEX_RETAIL_KEY_FILE"] = str(path)
            self.assertEqual(tool.retail_key(), RETAIL)

    def runtimes_key(self):
        source = (ROOT / "runtime/install/xex.cpp").read_text(encoding="utf-8", errors="replace")
        found = re.search(r"kRetailKey\s*=\s*\{([^}]*)\}", source)
        self.assertTrue(found, "runtime/install/xex.cpp no longer holds kRetailKey")
        return bytes(int(h, 16) for h in re.findall(r"0[xX]([0-9A-Fa-f]{2})", found.group(1)))

    def test_a_checkout_has_it_in_the_runtimes_source(self):
        # No variable set: the runtime's own source is where this repository keeps the key.
        self.assertEqual(tool.retail_key(), self.runtimes_key())

    def test_the_tool_does_not_carry_the_key(self):
        digits = self.runtimes_key().hex()
        text = (ROOT / "tools/exe_report.py").read_text(encoding="utf-8").lower()
        self.assertNotIn(digits, text)
        self.assertNotIn(digits[:16], text)
        self.assertNotIn(digits[16:], text)
        self.assertIsNone(re.search(r"(0x[0-9a-f]{2},\s*){15}0x[0-9a-f]{2}", text), "a 16-byte array is written in the tool")


# ---- the table and what the repository says --------------------------------------------------------------

class KnownTest(unittest.TestCase):
    def test_rows_are_well_formed(self):
        files = set()
        for row in tool.KNOWN:
            library, title, name, kind, media, version, base_version, file_sha, image_sha, sections = row
            self.assertRegex(file_sha, r"^[0-9a-f]{64}$")
            self.assertRegex(image_sha, r"^[0-9a-f]{64}$")
            self.assertRegex(media, r"^[0-9A-F]{8}$")
            self.assertIn(kind, tool.KINDS)
            self.assertIn(name, tool.ROLES)
            self.assertEqual(sections[0][0], "(headers)")
            for section_name, address, size, note, digest in sections:
                self.assertRegex(digest, r"^[0-9a-f]{16}$")
                self.assertIn(note, ("", "code", "zeros"))
                self.assertGreaterEqual(address, BASE)
            self.assertTrue(any(s[3] == "code" for s in sections), library)
            self.assertNotIn(file_sha, files)
            files.add(file_sha)

    def test_every_library_the_app_builds_is_in_the_table(self):
        libraries = {p.name for p in (ROOT / "config/abi").iterdir() if p.is_dir()}
        self.assertEqual(libraries, {row[0] for row in tool.KNOWN if row[3] in ("disc", "update")})

    def test_the_discs_files_are_the_ones_the_app_accepts(self):
        gradle = (ROOT / "android/app/build.gradle.kts").read_text(encoding="utf-8")
        accepted = dict(re.findall(r'KitTitle\("(\w+)", "default(?:_mp)?\.xex", listOf\("([0-9a-f]{64})"\)', gradle))
        accepted["mw3"] = re.search(r'val mw3ReleaseExecutableSha256 = "([0-9a-f]{64})"', gradle).group(1)
        accepted["mw3mp"] = re.search(r'val mw3ReleaseExecutableMpSha256 = "([0-9a-f]{64})"', gradle).group(1)
        # Black Ops III takes no executable of the disc, only its title update's: the disc's files are checked by name
        accepted.update(re.findall(r'KitTitle\("(bo3\w*)", "default(?:_zm)?\.xex", emptyList\(\),.*?discSha256 = listOf\("([0-9a-f]{64})"\)',
                                   gradle, re.S))
        self.assertEqual({row[0]: row[7] for row in tool.KNOWN if row[3] == "disc"}, accepted)

    def test_the_updates_images_are_the_ones_the_runtime_checks(self):
        source = (ROOT / "runtime/install/install.cpp").read_text(encoding="utf-8", errors="replace")
        checked = set(re.findall(r'kUpdateImageSha256 = "([0-9a-f]{64})"', source))
        self.assertEqual({row[8] for row in tool.KNOWN if row[3] == "update"}, checked)

    def test_a_game_is_known_by_the_title_id_the_runtime_gives_it(self):
        header = (ROOT / "runtime/title.h").read_text(encoding="utf-8", errors="replace")
        ids = {int(i, 16) for i in re.findall(r"#define T_TITLE_ID\s+0x([0-9A-Fa-f]{8})u", header)}
        self.assertEqual({row[1] for row in tool.KNOWN}, ids)
        self.assertEqual(set(tool.TITLES), ids)

    def test_what_the_games_share_is_no_evidence(self):
        # Bink's data section is the same in every game, and a few bytes or zeros are the same everywhere.
        bink = {(s[2], s[4]) for row in tool.KNOWN for s in row[9] if s[0] == "BINKBSS" and s[3] == ""}
        self.assertTrue(bink)
        for size, digest in bink:
            self.assertFalse(tool.evidence(size, "", digest))
        self.assertFalse(tool.evidence(tool.EVIDENCE - 1, "", "0" * 16))
        self.assertFalse(tool.evidence(0x1000, "zeros", "0" * 16))
        self.assertTrue(tool.evidence(0x1000, "code", "0" * 16))


# ---- which supported executable it is --------------------------------------------------------------------

def known_row(library, kind, e, name="default.xex"):
    x = e.xex
    return (library, x.title_id, name, kind, "%08X" % x.media_id, x.version, x.base_version, e.sha256, e.image_sha256,
            tuple(e.sections))


class MatchTest(unittest.TestCase):
    def setUp(self):
        self.saved = tool.KNOWN, tool.SHARED
        tool.KNOWN = (known_row("mw3", "disc", read(make_xex(make_image(seed=1)))),
                      known_row("cod4", "disc", read(make_xex(make_image(seed=50), title=0x415607E6))))
        tool.SHARED = tool._shared()

    def tearDown(self):
        tool.KNOWN, tool.SHARED = self.saved

    def test_the_same_file(self):
        self.assertIn("match      the same file as the supported disc's mw3 (default.xex campaign)",
                      report(make_xex(make_image(seed=1))))

    def test_another_header_round_the_same_image(self):
        text = report(make_xex(make_image(seed=1), media=0x99999999, version=9, region=0x00FF0000))
        self.assertIn("match      the same image as the supported disc's mw3 (default.xex campaign): "
                      "only the XEX header around it differs", text)
        self.assertNotIn("the same file", text)

    def test_the_same_code_with_other_data(self):
        text = report(make_xex(make_image(seed=1, data_seed=777)))
        self.assertIn("closest    the supported disc's mw3 (default.xex campaign): 3 of 4 sections identical", text)
        self.assertIn("identical: .rdata .text .reloc", text)
        self.assertIn("differ:    .data", text)
        self.assertIn("every section with code is identical to the supported executable's", text)

    def test_other_code(self):
        text = report(make_xex(make_image(seed=1, text_seed=4242)))
        self.assertIn("closest    the supported disc's mw3 (default.xex campaign)", text)
        self.assertIn("identical: .rdata .data .reloc", text)
        self.assertIn("the code sections differ from every supported executable's", text)

    def test_what_every_executable_has_in_common_is_not_a_match(self):
        # The headers and .tls are the same as the supported executables' (the PE headers are the same here, and
        # .tls is zeros); nothing else is. That says nothing of which executable it is.
        text = report(make_xex(make_image(seed=9000, text_seed=9001, data_seed=9002)))
        self.assertRegex(text, r"\.tls +\w{8} 00000030 ")
        self.assertIn("closest    no section of this executable is identical to one of the supported executables'", text)
        self.assertNotIn("verdict", text)

    def test_without_the_key_the_header_still_says_what_it_can(self):
        e = read(make_xex(make_image(seed=1), version=8), key=None)
        text = "\n".join(tool.report_lines(e))
        self.assertIn("closest    header fields equal to the supported disc's mw3 (default.xex campaign): media id, base version", text)
        self.assertNotIn("cod4", text)
        exact = "\n".join(tool.report_lines(read(make_xex(make_image(seed=1)), key=None)))
        self.assertIn("match      the same file as the supported disc's mw3 (default.xex campaign)", exact)
        self.assertNotIn("closest", exact)

    def test_two_files_are_compared(self):
        first = read(make_xex(make_image(seed=1)))
        second = read(make_xex(make_image(seed=1, data_seed=5), media=0x2222), label="other/default.xex")
        text = "\n".join(tool.compare_lines(first, second))
        self.assertIn("compare    other/default.xex with default.xex", text)
        self.assertIn("header fields that differ: media id 12345678 / 00002222", text)
        self.assertIn("sections that differ: .data", text)
        self.assertIn("64 KB pages identical: 0 of 1 (0%); those that differ lie between 82000000 and 82010000", text)
        same = "\n".join(tool.compare_lines(first, read(make_xex(make_image(seed=1)), label="b/default.xex")))
        self.assertIn("header fields that differ: none", same)
        self.assertIn("sections that differ: none", same)
        self.assertIn("64 KB pages identical: all 1", same)
        other_code = "\n".join(tool.compare_lines(first, read(make_xex(make_image(seed=1, text_seed=3)), label="b/default.xex")))
        self.assertIn("sections that differ: .text (code)", other_code)


# ---- a disc image, folders and the command line ----------------------------------------------------------

def make_disc(files):
    """A partition-only XDVDFS image (volume descriptor in sector 32, root directory in sector 33) with `files` at
    its root. The directory is a binary tree; a chain to the right, in name order, is a valid one."""
    sector = 2048
    layout, at = [], 34
    for name in sorted(files):
        layout.append((name, at, len(files[name])))
        at += (len(files[name]) + sector - 1) // sector
    table, places = bytearray(), []
    for name, start, size in layout:
        raw = name.encode("latin-1")
        record = struct.pack("<HHIIBB", 0, 0, start, size, 0x20, len(raw)) + raw
        places.append(len(table))
        table += record + b"\xff" * ((-len(record)) % 4)
    for i in range(len(layout) - 1):
        struct.pack_into("<H", table, places[i] + 2, places[i + 1] // 4)
    image = bytearray(at * sector)
    image[32 * sector:32 * sector + 20] = tool.MAGIC
    struct.pack_into("<II", image, 32 * sector + 0x14, 33, len(table))
    image[33 * sector:33 * sector + len(table)] = table
    for name, start, size in layout:
        image[start * sector:start * sector + size] = files[name]
    return bytes(image)


class DiscTest(unittest.TestCase):
    def test_the_executables_at_a_discs_root_are_found(self):
        sp, mp = make_xex(make_image(seed=1)), make_xex(make_image(seed=2))
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, "game.iso")
            path.write_bytes(make_disc({"default.xex": sp, "default_mp.xex": mp, "readme.txt": b"hello"}))
            self.assertEqual(dict(tool.disc_executables(str(path))), {"default.xex": sp, "default_mp.xex": mp})
            found = tool.sources([str(path)], lambda text: None)
            self.assertEqual([s.label for s in found], ["game.iso:default.xex", "game.iso:default_mp.xex"])
            self.assertEqual(found[0].sha256, hashlib.sha256(sp).hexdigest())

    def test_a_file_that_is_no_disc_image_is_not_taken_for_one(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, "other.bin")
            path.write_bytes(bytes(100000))
            self.assertIsNone(tool.disc_executables(str(path)))
            found = tool.sources([str(path)], lambda text: None)
            self.assertEqual((found[0].label, found[0].size, found[0].problem), (str(path), 100000, None))

    def test_a_disc_with_no_executable_is_said(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, "data.iso")
            path.write_bytes(make_disc({"readme.txt": b"hello"}))
            found = tool.sources([str(path)], lambda text: None)
            self.assertEqual(found[0].problem, "a disc image with no .xex file at its root")

    def test_a_folder_gives_its_executables_and_an_empty_one_is_said(self):
        with tempfile.TemporaryDirectory() as folder:
            Path(folder, "default_mp.xex").write_bytes(make_xex(make_image(seed=2)))
            Path(folder, "default.xex").write_bytes(make_xex(make_image(seed=1)))
            Path(folder, "notes.txt").write_text("x")
            found = tool.sources([folder], lambda text: None)
            self.assertEqual([os.path.basename(s.label) for s in found], ["default.xex", "default_mp.xex"])
            empty = Path(folder, "empty")
            empty.mkdir()
            self.assertIn("a Games on Demand folder holds a header file", tool.sources([str(empty)], lambda text: None)[0].problem)


class CommandLineTest(unittest.TestCase):
    def run_tool(self, *arguments, key=True, script=None):
        env = {k: v for k, v in os.environ.items() if k not in KEY_VARIABLES}
        if key:
            env["XEX_RETAIL_KEY"] = RETAIL.hex()
        with tempfile.TemporaryDirectory() as cwd:
            return subprocess.run([sys.executable, "-B", str(script or ROOT / "tools/exe_report.py"), *arguments],
                                  capture_output=True, text=True, env=env, cwd=cwd)

    def test_a_report_for_two_files_of_one_role(self):
        with tempfile.TemporaryDirectory() as folder:
            one, two = Path(folder, "a", "default.xex"), Path(folder, "b", "default.xex")
            for path, image in ((one, make_image(seed=1)), (two, make_image(seed=1, data_seed=3))):
                path.parent.mkdir()
                path.write_bytes(make_xex(image))
            done = self.run_tool(str(one), str(two))
            self.assertEqual(done.returncode, 0, done.stderr)
            out = done.stdout
            self.assertTrue(out.startswith("exe_report 1\n"))
            self.assertEqual(out.count("\nfile       "), 2)
            self.assertIn("title id   415608CB (Call of Duty: Modern Warfare 3)", out)
            self.assertIn("sha256     " + hashlib.sha256(one.read_bytes()).hexdigest(), out)
            self.assertIn("sections   name       address  size     sha256 (first 16 digits)", out)
            self.assertEqual(out.count("\ncompare    "), 1)
            self.assertIn("sections that differ: .data", out)
            self.assertNotIn(RETAIL.hex(), out + done.stderr)
            self.assertIn("decrypting", done.stderr)
            out.encode("ascii")

    def test_campaign_and_multiplayer_are_not_compared_with_each_other(self):
        with tempfile.TemporaryDirectory() as folder:
            Path(folder, "default.xex").write_bytes(make_xex(make_image(seed=1)))
            Path(folder, "default_mp.xex").write_bytes(make_xex(make_image(seed=2)))
            done = self.run_tool(folder)
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertEqual(done.stdout.count("\nfile       "), 2)
            self.assertNotIn("compare", done.stdout)

    def test_an_iso_on_the_command_line(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, "game.iso")
            path.write_bytes(make_disc({"default.xex": make_xex(make_image(seed=1)), "default_mp.xex": make_xex(make_image(seed=2))}))
            done = self.run_tool(str(path))
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertIn("file       game.iso:default.xex  (", done.stdout)
            self.assertIn("file       game.iso:default_mp.xex  (", done.stdout)
            self.assertIn("looking for executables in", done.stderr)

    def test_a_missing_file_is_said_and_the_others_still_reported(self):
        with tempfile.TemporaryDirectory() as folder:
            one = Path(folder, "default.xex")
            one.write_bytes(make_xex(make_image(), encryption=0))
            done = self.run_tool(str(Path(folder, "nothing.xex")), str(one))
            self.assertEqual(done.returncode, 1)
            self.assertIn("not read   cannot be read:", done.stdout)
            self.assertIn("title id   415608CB", done.stdout)

    def test_no_arguments_prints_the_usage_and_help_succeeds(self):
        done = self.run_tool()
        self.assertEqual(done.returncode, 2)
        self.assertIn("python tools/exe_report.py default.xex", done.stdout)
        self.assertEqual(self.run_tool("--help").returncode, 0)
        self.assertEqual(self.run_tool("--nonsense", "x").returncode, 2)

    def test_no_key_says_what_was_not_read(self):
        with tempfile.TemporaryDirectory() as folder:
            one = Path(folder, "default.xex")
            one.write_bytes(make_xex(make_image()))
            # A copy of the tool in a folder with no checkout around it: the key is nowhere it looks.
            copy = Path(folder, "alone", "tools", "exe_report.py")
            copy.parent.mkdir(parents=True)
            copy.write_text((ROOT / "tools/exe_report.py").read_text(encoding="utf-8"), encoding="utf-8")
            done = self.run_tool(str(one), key=False, script=copy)
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertIn("not read   the image and its sections: the retail key was not found (looked in XEX_RETAIL_KEY, ", done.stdout)
            self.assertIn("media id   12345678", done.stdout)
            self.assertNotIn("\nsections   ", done.stdout)

    def test_a_table_row_is_what_the_table_holds(self):
        with tempfile.TemporaryDirectory() as folder:
            one = Path(folder, "default.xex")
            one.write_bytes(make_xex(make_image(seed=1)))
            done = self.run_tool("--table", str(one))
            self.assertEqual(done.returncode, 0, done.stderr)
            row = done.stdout[done.stdout.index("    _row("):]
            self.assertTrue(row.startswith("    _row(\"?\", 0x415608CB, \"default.xex\", \"?\", \"12345678\", 7, 7,"))
            made = eval(row.replace('_row("?"', '_row("lib"', 1).replace('"?",', '"disc",', 1).strip().rstrip(","), {"_row": tool._row})
            read_back = read(one.read_bytes())
            self.assertEqual((made[0], made[3], made[7], made[8]), ("lib", "disc", read_back.sha256, read_back.image_sha256))
            self.assertEqual(made[9], tuple(read_back.sections))


if __name__ == "__main__":
    unittest.main()
