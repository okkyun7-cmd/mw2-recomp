#!/usr/bin/env python3
"""What an Xbox 360 executable is, as a short report a player can paste into Discord.

    python tools/exe_report.py default.xex [default_mp.xex ...]
    python tools/exe_report.py "Call of Duty - Modern Warfare 3.iso"     # the .xex files at its root
    python tools/exe_report.py <a folder with .xex files> <a title update's or a Games on Demand header file>

For each executable it prints the SHA-256 and size of the file, the XEX header's title id, media id, version,
base version and region, and, when the image can be unpacked, the SHA-256 and size of the image and of each
section of it, then says which of the executables this project supports it is closest to (KNOWN below: hashes,
sizes and version numbers only, no game data) and which sections are identical. With two or more executables
it also compares the others with the first. What the app builds is the recompiled code of one exact
executable, so the sections say whether another pressing or another title update holds the same code under
another header.

Nothing is written and nothing is sent: the files are only read. The report goes to the standard output, what
the tool is doing to the standard error. Pure Python, standard library only.

What cannot be read, and what is said then:
  * The image is encrypted with the console's retail key, which this file does not carry. It is taken, in
    order, from XEX_RETAIL_KEY (32 hex digits), XEX_RETAIL_KEY_FILE (a file holding them),
    XenonRecomp/XenonUtils/xex.h (beside this folder or under XENON_RECOMP) and runtime/install/xex.cpp of this
    checkout: where tools/xexdump.py and the app's runtime keep it. Run from a checkout, it is found. Without
    it the report holds the header and the file's hashes, and says that the sections were not read.
  * Compression other than none and "basic" (raw blocks: what every executable of the eight games is, and the
    only kinds the app's runtime reads, runtime/install/xex.cpp) is not unpacked here, nor is a delta patch
    (.xexp), whose header is reported. A Games on Demand package (its header file) and a title update are
    recognised and their headers reported; what is inside them is not read.
"""
import hashlib
import os
import re
import struct
import sys

REPORT = 1

# ---------------------------------------------------------------------------------------------------------
# What this project supports (hashes, sizes and version numbers only: no game data).
#
# One row for each executable: (library, title id, file name, kind, media id, version, base version,
# SHA-256 of the file, SHA-256 of the image, sections), a section being (name, address, size, note, the first
# 16 hexadecimal digits of the SHA-256 of its bytes). The library is the name of config/abi/<library>/. kind is
#   disc    the file on the supported disc: the one the app takes (android/app/build.gradle.kts, kitGames)
#   update  the executable a title update makes of the disc's, which the runtime recompiles (Advanced
#           Warfare's multiplayer with title update 17, Black Ops III's two with title update 5); its file
#           differs with the pressing the update was made for, its image is what runtime/install/install.cpp
#           checks (kUpdateImageSha256)
#   other   an executable of a supported game's disc set that the app does not take (an install disc's)
# A variant a player reports is one more row: `tools/exe_report.py --table <its files>` prints it, to be put
# in here by hand with the library and kind it is for.
# ---------------------------------------------------------------------------------------------------------
def _row(library, title, name, kind, media, version, base_version, file_sha, image_sha, sections):
    """One row of KNOWN. `sections` is the text of the report's section lines, pasted as they are printed:
    name, address, size, the first 16 digits of the SHA-256, and a note ("code" or "zeros") or none."""
    parsed = []
    for line in sections.strip().splitlines():
        parts = line.split()
        parsed.append((parts[0], int(parts[1], 16), int(parts[2], 16), parts[4] if len(parts) > 4 else "", parts[3]))
    return (library, title, name, kind, media, version, base_version, file_sha, image_sha, tuple(parsed))


KNOWN = (
    _row("mw2", 0x41560817, "default.xex", "disc", "2C8C0267", 10, 10,
         "990e640d3a92544f9d585e71faf1ab65082d37ec6f5865b2599335fa123bf6ff",
         "9d34f190f72bb663f3e9fe1e6e949bb41d895841d975c7c570c68b2cbff56e24",
         """
           (headers)  82000000 00000600 3bea6427a49ba980
           .rdata     82000600 0006A2C4 545fe912c8710e1f
           .pdata     8206AA00 00015BE8 d9ace0a83ac0ed11
           BINKBSS    82080600 000028E0 8559f24b6b9923e1
           .text      82090000 00361D74 0a4f29db12106b96  code
           BINK       823F1E00 000106C4 f05f80c3e83a2e16  code
           .data      82410000 01A3FC5C 2ce65aa269351779
           .tls       83E4FE00 00000029 9e1736c43d19118e  zeros
           BINKDATA   83E50000 00003D88 56ec9c08e788c9fc
           .XBMOVIE   83E53E00 0000000C 2a44b8f1c527ae2c
           .XEXID     83E54000 00000004 df3f619804a92fdb  zeros
           .idata     83E60000 000003BE f825e4a09a6e4808
           .XBLD      83E70000 000000A0 ace47af5ef5a147f
           .reloc     83E70200 00048618 7f6deba5ccac6263
"""),
    _row("mw2mp", 0x41560817, "default_mp.xex", "disc", "2C8C0267", 10, 10,
         "aacc47aff3221f3bd9129e80827fd3bcd74aa43bf74bb5c5ddbd0597c0d5fcde",
         "bc439f751a565427a027ea8ca66f0fb8fd5a98b1483f866a68030b3523ab6d62",
         """
           (headers)  82000000 00000600 0d5985f450139f1c
           .rdata     82000600 0007E184 0ea7448f04170f25
           .pdata     8207E800 000169D8 65cd3eb82c214658
           BINKBSS    82095200 000028E0 8559f24b6b9923e1
           .text      820A0000 0038D4C4 576d86e47d0251ea  code
           BINK       8242D600 000106C4 671d6df6f4499f88  code
           .data      82440000 018FB6C4 6a2421d435cf7c04
           .tls       83D3B800 00000031 78877fa898f0b4c4  zeros
           BINKDATA   83D3BA00 00003D88 b6a555cd5da8a7bf
           .XBMOVIE   83D3F800 0000000C 2a44b8f1c527ae2c
           .XEXID     83D3FA00 00000004 df3f619804a92fdb  zeros
           .idata     83D40000 000003E2 81f1d5d40350a18d
           .XBLD      83D50000 000000C0 0f62298e8eeee84d
           .reloc     83D50200 0004DF78 1c76269b1c018241
"""),
    _row("mw3", 0x415608CB, "default.xex", "disc", "30775D59", 2, 2,
         "e94de720373d668a2bd592dfc74339bfbbc98cca993176fcd055b1449633bcd1",
         "588864af9b2ad21f0b6976cb55dfef46a0cd46cb3a84e5c71c89f49909db942e",
         """
           (headers)  82000000 00000600 92a3f36befe3406a
           .rdata     82000600 00066BCC 4362c7b0a3be7013
           .pdata     82067200 0001D580 88606e4d10ba5b64
           BINKBSS    82084800 000028E0 8559f24b6b9923e1
           .text      82090000 004566BC 420dc98763fa748f  code
           BINK       824E6800 00010A24 3c9bad00147cdee2  code
           .data      82500000 01D6CF24 80ed1b1de7e04359
           .tls       8426D000 00000035 353fd628b7f6e7d4  zeros
           .XBMOVIE   8426D200 0000000C 2a44b8f1c527ae2c
           BINKDATA   8426D400 00003D88 bfa6501fa93f8fc1
           .XEXID     84271200 00000004 df3f619804a92fdb  zeros
           .idata     84280000 000004B4 71d107a64d7af846
           .XBLD      84290000 000000E0 0e56b35f276e818c
           .reloc     84290200 00056680 141ef62585d4c41d
"""),
    _row("mw3mp", 0x415608CB, "default_mp.xex", "disc", "30775D59", 2, 2,
         "0d7669844122b8f94e29ec87baf6bf0a7b84ab4abad8a82b43aa444682f90f7c",
         "338dcb62511f93ae9c26cc7830f93f930b6b7dda9230645dd361acb3927cb79d",
         """
           (headers)  82000000 00000600 0a2c768ebf1e023f
           .rdata     82000600 00078C3C 2a0c48a2631d3521
           .pdata     82079400 0001F278 eb35fb93bf12f679
           BINKBSS    82098800 000028E0 8559f24b6b9923e1
           .text      820A0000 004CA954 5339c15f779d09f7  code
           BINK       8256AA00 00010A24 3dfa3344402fa32d  code
           .data      82580000 0195CB64 96af06fb8b844b2c
           .tls       83EDCC00 00000039 65a16cb7861335d5  zeros
           .XBMOVIE   83EDCE00 0000000C 2a44b8f1c527ae2c
           BINKDATA   83EDD000 00003D88 75fbbe94570745f1
           .XEXID     83EE0E00 00000004 df3f619804a92fdb  zeros
           .idata     83EF0000 000004C4 5369e1ff65ae1e9d
           .XBLD      83F00000 000000E0 0e56b35f276e818c
           .reloc     83F00200 0005CBA4 84e69948501db993
"""),
    _row("cod4", 0x415607E6, "default.xex", "disc", "15E8CF88", 1, 1,
         "f6b848ac4ecf2b12881223e4c3cd63c49ae36e1fadc6f2179428033274602739",
         "643fb33e0daf41f13187129fa4c99700113117ce3fb265ed26f3acc1f373dfcc",
         """
           (headers)  82000000 00000400 22c717369ac606f6
           .rdata     82000400 0007776C 401dd4825c718f35
           .pdata     82077C00 0000EAF8 1d68a8a5e2af25f1
           BINKBSS    82086800 000028E0 8559f24b6b9923e1
           .text      82090000 002A4F1C c14df5f1d4aabbe9  code
           BINK       82335000 000106C4 4858be83a5903074  code
           .data      82350000 01717BA0 67745e0f69e5a0bc
           BINKDATA   83A67C00 00003D88 eaeecc40cb92d21d
           .XBMOVIE   83A6BA00 0000000C 2a44b8f1c527ae2c
           .tls       83A6BC00 00000025 ab24a95f44ceca5d  zeros
           .XEXID     83A6BE00 00000004 df3f619804a92fdb  zeros
           .idata     83A70000 00000352 135a19c90360d5f3
           .XBLD      83A80000 000000A0 03f78b2756b3154e
           .reloc     83A80200 0003E478 60e35cb8384579a8
"""),
    _row("cod4mp", 0x415607E6, "default_mp.xex", "disc", "15E8CF88", 1, 1,
         "9aae8db5b38f0b394f9052d1ee9c8b1f18038ff86fc5f4110f173f66043a0cc6",
         "9f592b530af69f1050056afcd4315eb2146836349575434a651f8f9d7f153546",
         """
           (headers)  82000000 00000600 471d7e5dd3ee719f
           .rdata     82000600 00089954 ae4ab4fa512371bb
           .pdata     8208A000 0000ED30 38c9869fcdd9563d
           BINKBSS    82098E00 000028E0 8559f24b6b9923e1
           .text      820A0000 002C5D94 ab287fcab7eb8137  code
           BINK       82365E00 000106C4 43c3704cf8a42e3a  code
           .data      82380000 02FD9080 9f389512e1f5b3ce
           BINKDATA   85359200 00003D88 7c2c36bb1dea6a3d
           .tls       8535D000 0000002D 8a1020634191c27b  zeros
           .XBMOVIE   8535D200 0000000C 2a44b8f1c527ae2c
           .XEXID     8535D400 00000004 df3f619804a92fdb  zeros
           .idata     85360000 000003B6 e9edaeb6bed1e64f
           .XBLD      85370000 000000B0 8bd4def05b26aa6d
           .reloc     85370200 00042450 4a1d86d4cf956b3e
"""),
    _row("waw", 0x4156081C, "default.xex", "disc", "17723718", 8, 8,
         "a2ab3112c97c6e41203e557cef8f30fe4e58aeee3dc77e6804a7426013a53954",
         "d10555cf3069d17ffebc31aba77fa3de5dd25f0079e7432837c333d34845b482",
         """
           (headers)  82000000 00000600 c83a235733a8813d
           .rdata     82000600 000B5494 8172054e6264ba83
           .pdata     820B5C00 00014D10 90307b6bba353acc
           BINKBSS    820CAA00 000028E0 8559f24b6b9923e1
           .text      820D0000 003A0EBC e72c1577a77299f4  code
           BINK       82471000 000106C4 e38036f6a2ef4478  code
           .data      82490000 02A0C71C b3df50281d63681a
           .tls       84E9C800 0000005D 1eefd23eeb05a98e
           .XBMOVIE   84E9CA00 0000000C 2a44b8f1c527ae2c
           BINKDATA   84E9CC00 00003D88 f9156d2a36618517
           .XEXID     84EA0A00 00000004 df3f619804a92fdb  zeros
           .idata     84EB0000 0000045E f928beb15619ae03
           .XBLD      84EC0000 000000B0 796d88e2d89b3772
           .reloc     84EC0200 0005540C c6375d3ed3740041
"""),
    _row("wawmp", 0x4156081C, "default_mp.xex", "disc", "17723718", 8, 8,
         "d0559721e86aabb9ca38720504719d36b4873827960a7efb0e87cc562d6abce9",
         "e345ae09b5b4d611641fed0c60c64098918a9e7732d30288a1f44a409d4370fd",
         """
           (headers)  82000000 00000600 5ad1143e805f1f74
           .rdata     82000600 000B0324 da4b2bb623affa6e
           .pdata     820B0A00 00013CC8 66d85ae237ebbbfc
           BINKBSS    820C4800 000028E0 8559f24b6b9923e1
           .text      820D0000 0038734C c7c5c4a1eeb11bc2  code
           BINK       82457400 000106C4 879d8c7acba84e8e  code
           .data      82470000 03BAC4C4 c608c70f25d766c3
           .tls       8601C600 00000039 5c9dba1160958fbb
           BINKDATA   8601C800 00003D88 bae07323f17f203b
           .XBMOVIE   86020600 0000000C 2a44b8f1c527ae2c
           .XEXID     86020800 00000004 df3f619804a92fdb  zeros
           .idata     86030000 0000045A 95da625ad602527a
           .XBLD      86040000 000000B0 796d88e2d89b3772
           .reloc     86040200 00051574 768ac42daf8befe6
"""),
    _row("bo1", 0x41560855, "default.xex", "disc", "0AEB2159", 3, 3,
         "6027bd4fa4edc750fc60f544ef51feca766290f8a2785e91ebdda6368f281851",
         "5e73fcb4d87dd785db739cfe031646db050882b5e481eb6a38d24acf03e115dd",
         """
           (headers)  82000000 00000600 50f71584b78aa9f3
           .rdata     82000600 000F3CB8 5f3bc7c1764ebc8b
           .pdata     820F4400 0001B950 74373c3face91797
           BINKCONS   8210FE00 00002920 caa363bb3bf6b14a
           .text      82120000 004F2CC0 e4c771a92b66deb3  code
           BINK       82612E00 0000F7A8 8d6a633fb9591d5a  code
           BINKBSS    82630000 000003B8 f438a4e713df6a98  zeros
           .data      82630400 019B81C4 78354e82b360cf18
           .tls       83FE8600 00000071 5f80e9e19c9be372
           .XBMOVIE   83FE8800 0000000C 2a44b8f1c527ae2c
           BINKDATA   83FE8A00 00003D68 fcb4b56e0f9f3e3a
           .XEXID     83FEC800 00000004 df3f619804a92fdb  zeros
           .idata     83FF0000 000004A4 c76b4dcf6115772b
           .XBLD      84000000 00000120 001f9f04aa4e6a43
           .reloc     84000200 0006B094 e84cae6437dac5db
"""),
    _row("bo1mp", 0x41560855, "default_mp.xex", "disc", "0AEB2159", 3, 3,
         "b76de77a5b29994579f01d8bfd1f14bc902505dff366ced150851a0c8a7b17f5",
         "a9c58e873e390842a361e97764c45483131ccf296585296570f6fbe5f94aaa45",
         """
           (headers)  82000000 00000600 030465fd0c3705ff
           .rdata     82000600 001006B0 f37abe11d4c009d7
           .pdata     82100E00 0001E6D0 36e1ee8ac0231221
           BINKCONS   8211F600 00002920 caa363bb3bf6b14a
           .text      82130000 00555340 d9ef3cea025ac571  code
           BINK       82685400 0000F7A8 83ce3adb5f9214c6  code
           BINKBSS    826A0000 000003B8 f438a4e713df6a98  zeros
           .data      826A0400 01EB7804 dd211c4002eedb47
           .tls       84557E00 00000071 5f80e9e19c9be372
           .XBMOVIE   84558000 0000000C 2a44b8f1c527ae2c
           BINKDATA   84558200 00003D68 669cad37c3777253
           .XEXID     8455C000 00000004 df3f619804a92fdb  zeros
           .idata     84560000 000004CC 329838e99daf162c
           .XBLD      84570000 00000130 94fa15fda2ad08a8
           .reloc     84570200 00073720 7ce0151a9b22fc57
"""),
    _row("aw", 0x41560914, "default.xex", "disc", "4FA17C64", 10, 10,
         "a8b1e99c27d6d03a0b0700e6eada1e7d24ee4b194e3c9fa844f16c25f8376a73",
         "2e3915ef0ed466a05d364dab131ee7fc682062278f2d4fc908b1a23efe73b7bb",
         """
           (headers)  82000000 00000600 3dc6fdf74fd8d44f
           .rdata     82000600 00098DEC 5592918fa59eb393
           .pdata     82099400 00029688 0d711da8c16f7cb5
           BINKCONS   820C2C00 00004960 6b82846e1ad419c2
           .const     820C7600 00000002 96a296d224f285c6  zeros
           .text      820D0000 00634424 81e8dd93d2ba5ed7  code
           .interpr   82704600 000099C4 74f054eb77f9f3aa  code
           BINK       8270E000 0002A938 4cc18fb10db4235e  code
           RADCODE    82738A00 00000AF4 0c6c8d0be5964589  code
           .code      82739600 00000009 3e7077fd2f66d689  code
           BINKBSS    82740000 00005FE8 f6a17ae06fa32d6c  zeros
           .data      82746000 025BBA05 bd0e872abdc18c37
           .tls       84D01C00 00000039 65a16cb7861335d5  zeros
           .XBMOVIE   84D01E00 0000000C 2a44b8f1c527ae2c
           BINKDATA   84D02000 00002C10 aa4ac36530345eb4
           RADDATA    84D04E00 00000024 3b3704cbeeba3e1a
           .XEXID     84D05000 00000004 df3f619804a92fdb  zeros
           .idata     84D10000 00000528 8b74d9ca2c390cf2
           .XBLD      84D20000 00000120 934d35bcaad9a590
           .reloc     84D20200 00067E00 caaa0e0081ec569c
"""),
    _row("awmp", 0x41560914, "default_mp.xex", "disc", "4FA17C64", 10, 10,
         "3ef96359f96ee7994e43de70f56a9c2a019d5b841f11318ca2dffdb717b265f8",
         "893060294c8d8822b184ff2ef40d8c98b4e08d236b4e16748ea273af7ab70464",
         """
           (headers)  82000000 00000600 68925edb04feb760
           .rdata     82000600 000AACDC 51a3e5d49500573a
           .pdata     820AB400 0002B210 aaf64edff0e16073
           BINKCONS   820D6800 00004960 37cf11a379b6938e
           .const     820DB200 00000001 6e340b9cffb37a98  zeros
           .text      820E0000 007515EC 6282061ba5b2e8e0  code
           BINK       82831600 0002A938 659cadbe4ea46af6  code
           RADCODE    8285C000 00000AF4 50cfd47e379a48a6  code
           .interpr   8285CC00 00009958 dc56d961f4eda821  code
           BINKBSS    82870000 00005FE8 f6a17ae06fa32d6c  zeros
           .data      82876000 023B4681 26aa9f88fa17c43d
           .XBMOVIE   84C2A800 0000000C 2a44b8f1c527ae2c
           BINKDATA   84C2AA00 00002C10 e1e6a2facf3f252a
           RADDATA    84C2D800 00000024 3b3704cbeeba3e1a
           .tls       84C2DA00 00000039 65a16cb7861335d5  zeros
           .XEXID     84C2DC00 00000004 df3f619804a92fdb  zeros
           .idata     84C30000 0000058C 6d60f192fad8ddf9
           .XBLD      84C40000 00000120 934d35bcaad9a590
           .reloc     84C40200 00067E00 caaa0e0081ec569c
"""),
    _row("awmp17", 0x41560914, "default_mp.xex", "update", "4FA17C64", 4368, 4368,
         "5956d5840eaaf514f870ee48ca8d642bb7c3cf58f952a61dd89fd1f74d6ef02c",
         "9112629a870d860e17f4f30abe3c1c60ae2919d9697e58ddf12552ab74efaf55",
         """
           (headers)  82000000 00000600 de80ca2b5b6bc349
           .rdata     82000600 000B3604 227ab9fe7ca89ee0
           .pdata     820B3E00 0002CDC8 b1af731e7dfb54d3
           BINKCONS   820E0C00 00004960 20506bade685c9c1
           .const     820E5600 00000001 6e340b9cffb37a98  zeros
           .text      820F0000 006E45B4 6c528c44ec0af940  code
           BINK       827D4600 0002A938 49d4e6fe7c594868  code
           RADCODE    827FF000 00000AF4 62b1e2e9ce7db02d  code
           .interpr   827FFC00 00008718 cb11c6a5a86c05ec  code
           BINKBSS    82810000 00005FE8 f6a17ae06fa32d6c  zeros
           .data      82816000 0266EB81 3bb83244121d6d76
           .XBMOVIE   84E84C00 0000000C 2a44b8f1c527ae2c
           BINKDATA   84E84E00 00002C10 113498c60a6e987e
           RADDATA    84E87C00 00000024 3b3704cbeeba3e1a
           .tls       84E87E00 00000039 65a16cb7861335d5  zeros
           .XEXID     84E88000 00000004 df3f619804a92fdb  zeros
           .idata     84E90000 0000058C 16d1ca910979f59f
           .XBLD      84EA0000 00000120 e0ae4f763cffd34b
           .reloc     84EA0200 0007AA2C 4150ce8460fecc78
"""),
    _row("ghosts", 0x415608FC, "default.xex", "disc", "3CC5A411", 5, 5,
         "3e6f27984e295394abb16d9e24662c73162ccc98c09161e5fcfa39a2c9c363f0",
         "283f5c4790e4e18f46d763ed3e59ab9d7bec4826b4b7e73863e028f084999d03",
         """
           (headers)  82000000 00000600 b473143f91703081
           .rdata     82000600 000A55CC 0e4248bc57516bb4
           .pdata     820A5C00 00025AC8 b5a38eed56f14405
           BINKCONS   820CB800 00004960 e5edcd58812a4588
           .const     820D0200 00000002 96a296d224f285c6  zeros
           .text      820E0000 0058C214 29f72a36a7f7f1dc  code
           .interpr   8266C400 000099C4 f96f4a9bf60977e9  code
           BINK       82675E00 0002B318 599b0c096e18f2f2  code
           RADCODE    826A1200 00000AF4 0beffb7e8f2ccda9  code
           .code      826A1E00 00000009 3e7077fd2f66d689  code
           BINKBSS    826B0000 00005FE8 f6a17ae06fa32d6c  zeros
           .data      826B6000 01D873E5 40b8c342f49800d6
           .tls       8443D400 0000002D 8a1020634191c27b  zeros
           .XBMOVIE   8443D600 0000000C 2a44b8f1c527ae2c
           BINKDATA   8443D800 00002C10 3a150a4b84809558
           RADDATA    84440600 00000024 3b3704cbeeba3e1a
           .XEXID     84440800 00000004 df3f619804a92fdb  zeros
           .idata     84450000 00000460 78c01a2d5b7bb067
           .XBLD      84460000 000000F0 6f3aabf34888836f
           .reloc     84460200 0006C1B8 7361306ab92085af
"""),
    _row("ghostsmp", 0x415608FC, "default_mp.xex", "disc", "3CC5A411", 5, 5,
         "342ac383bdcee178666c5f1cab39e32b51744bf2e8d06c5a6741da45164b8c1c",
         "e5d462e21a7cd8a45d6a23051cbe78e4337780aa1a40c9563632eb88be16b70f",
         """
           (headers)  82000000 00000600 0a8078c42983c98d
           .rdata     82000600 000B9BA4 34a5987bcaf33cac
           .pdata     820BA200 0002B1D0 14c6bd3654a701b4
           BINKCONS   820E5400 00004960 9ca9b223264fd008
           .const     820E9E00 00000002 96a296d224f285c6  zeros
           .text      820F0000 0069B26C f8baece3996317f0  code
           .interpr   8278B400 000099C4 91c18d96efbd56bc  code
           BINK       82794E00 0002B318 b3162cb8527e0d11  code
           RADCODE    827C0200 00000AF4 2598f0acf063afdf  code
           .code      827C0E00 00000009 3e7077fd2f66d689  code
           BINKBSS    827D0000 00005FE8 f6a17ae06fa32d6c  zeros
           .data      827D6000 01C39885 c287a85312371a4b
           .tls       8440FA00 00000031 78877fa898f0b4c4  zeros
           .XBMOVIE   8440FC00 0000000C 2a44b8f1c527ae2c
           BINKDATA   8440FE00 00002C10 c754866b837e9bb5
           RADDATA    84412C00 00000024 3b3704cbeeba3e1a
           .XEXID     84412E00 00000004 df3f619804a92fdb  zeros
           .idata     84420000 000004B0 8d68fcc9fd24d3be
           .XBLD      84430000 000000F0 6f3aabf34888836f
           .reloc     84430200 00077E00 fb3d043c461ae244
"""),
    _row("bo3", 0x4156091D, "default.xex", "disc", "33B8D0AD", 5, 5,
         "e64ed5fa25ca8c97d3970efc9b0d17bc32253cc43dbf9f5f96637aada064d8bb",
         "6743e9c2a4cbdf544598dcafb797acc1e92e6965ca17bd08452840d4f5a2ce35",
         """
           (headers)  82000000 00000600 aabf80a3a8b8f2b5
           .rdata     82000600 00109B5C 4e27baf9c3692ed3
           .pdata     8210A200 000363C8 325734da1a1d5fb8
           BINKCONS   82140600 00004960 34186c2bb6436033
           .text      82150000 00904824 3f50b7d8cdc62b71  code
           .interpr   82A54A00 000060B8 96241fd6936d55f6  code
           BINK       82A5AC00 00029E68 36dd8bf259df3166  code
           RADCODE    82A84C00 00000AF4 a6269027be97316e  code
           BINKBSS    82A90000 00005FE8 f6a17ae06fa32d6c  zeros
           .data      82A96000 01E1BB5C 61c294d61a230254
           .tls       848B1C00 00002159 d01e66411fa70a4e
           .XBMOVIE   848B3E00 0000000C 2a44b8f1c527ae2c
           BINKDATA   848B4000 00002C10 45d239996d0e3c78
           RADDATA    848B6E00 00000024 3b3704cbeeba3e1a
           .idata     848C0000 00000524 af93e3f414fe0d9f
           .XBLD      848D0000 00000120 633d563bd5f87e49
           .reloc     848D0200 00037E00 341c58d03fd87ed9
"""),
    _row("bo3zm", 0x4156091D, "default_zm.xex", "disc", "33B8D0AD", 5, 5,
         "d0eb63c97f69cf14ecaf5171429fa4afcce6f0fd5ca3d774c7a0af343f33fe4e",
         "c432ff5659abc160320c6593e241a1abf2377a09f5053ebf51b8abc76d3bdd6d",
         """
           (headers)  82000000 00000600 dcab838ac64c6c07
           .rdata     82000600 0010988C edfe121c29938fec
           .pdata     8210A000 00036038 4b6d3abdcae2a2d6
           BINKCONS   82140200 00004960 03fb7c46645556c4
           .text      82150000 008F6C8C 76fba0e68d342862  code
           .interpr   82A46E00 000060B8 1a3b65e8b8c58be6  code
           BINK       82A4D000 00029E68 166be09246c49b3b  code
           RADCODE    82A77000 00000AF4 ea17eed3a183ceab  code
           BINKBSS    82A80000 00005FE8 f6a17ae06fa32d6c  zeros
           .data      82A86000 01D1719C d5361f575baa8c03
           .tls       8479D200 00002159 d01e66411fa70a4e
           .XBMOVIE   8479F400 0000000C 2a44b8f1c527ae2c
           BINKDATA   8479F600 00002C10 5e6d7453d65a3730
           RADDATA    847A2400 00000024 3b3704cbeeba3e1a
           .idata     847B0000 00000524 af93e3f414fe0d9f
           .XBLD      847C0000 00000120 633d563bd5f87e49
           .reloc     847C0200 00037E00 341c58d03fd87ed9
"""),
    _row("bo3", 0x4156091D, "default.xex", "update", "33B8D0AD", 2053, 2053,
         "27a027958219689df5aed505c0f7262d86c176a794071552c9b62985da74f096",
         "1368d16af20790dd735b82edf700fdf2dfacdbb42f4755fc55f62938fd31d454",
         """
           (headers)  82000000 00000600 7ee69d80fbe3fa16
           .rdata     82000600 0010B0A4 440fd54a60017b1f
           .pdata     8210B800 0002F398 821634edaaa24c35
           BINKCONS   8213AC00 00004960 71d86d4dae51a1e1
           .text      82140000 00952F84 9bc3de13086b5557  code
           BINK       82A93000 00029E68 79983249ec97974e  code
           RADCODE    82ABD000 00000AF4 dbcbafeeeab76ee7  code
           .interpr   82ABDC00 000062C0 f41f329ee9be0860  code
           BINKBSS    82AD0000 00005FE8 f6a17ae06fa32d6c  zeros
           .data      82AD6000 01E32718 44d1a883ff3b7738
           .XBMOVIE   84908800 0000000C 2a44b8f1c527ae2c
           .tls       84908A00 00002179 f9a0c021f835f1d4
           BINKDATA   8490AC00 00002C10 077fc0962ee92528
           RADDATA    8490DA00 00000024 3b3704cbeeba3e1a
           .idata     84910000 00000504 324461ae6b4a20e0
           .XBLD      84920000 00000130 93b741172652dcf8
           .reloc     84920200 0004FE00 451074c4c35e8e43
"""),
    _row("bo3zm", 0x4156091D, "default_zm.xex", "update", "33B8D0AD", 2053, 2053,
         "59554cd7fc42ab53aa8be4515564d1614fe418a05f32d610eaee0869c07a02ea",
         "c30f6d88a19390dea7515442289d42188b866e327098eddede1785ec536c86f8",
         """
           (headers)  82000000 00000600 84045959035ee57a
           .rdata     82000600 0010AAD4 d0b95ade093b403a
           .pdata     8210B200 0002F030 755f319ff9ad73f2
           BINKCONS   8213A400 00004960 49a261bf335aa241
           .text      82140000 00944DCC c9f3bf552856e4d8  code
           BINK       82A84E00 00029E68 dd67250453ad4816  code
           RADCODE    82AAEE00 00000AF4 42510b849a430ff0  code
           .interpr   82AAFA00 000062C0 e87eda6edcd756fd  code
           BINKBSS    82AC0000 00005FE8 f6a17ae06fa32d6c  zeros
           .data      82AC6000 01DA01F8 4994e982745c63b9
           .XBMOVIE   84866200 0000000C 2a44b8f1c527ae2c
           .tls       84866400 00002179 f9a0c021f835f1d4
           BINKDATA   84868600 00002C10 ee6d2fa6e42141ab
           RADDATA    8486B400 00000024 3b3704cbeeba3e1a
           .idata     84870000 000004F8 ba1ebbb6cbda9601
           .XBLD      84880000 00000130 93b741172652dcf8
           .reloc     84880200 0004FE00 451074c4c35e8e43
"""),
    _row("aw", 0x41560914, "default.xex", "other", "4469A909", 7, 7,
         "740982a86be39bda897dc22a1f8d0706e877b3568d6d7912a9115fac82741eb2",
         "5e7eb6bf604b60eb0a3cfaae2ac71819af6fc22badfac1f5387fcacff4310781",
         """
           (headers)  82000000 00000600 a95a7ad150cb059d
           .rdata     82000600 00098D3C e468b348e2754899
           .pdata     82099400 00029678 d3c80a3341458dc4
           BINKCONS   820C2C00 00004960 ef1e78d2ae11774c
           .const     820C7600 00000002 96a296d224f285c6  zeros
           .text      820D0000 00633FEC c2c9de3aefecef59  code
           .interpr   82704000 000099C4 9a264e34b924aa13  code
           BINK       8270DA00 0002A938 e271917313544f4a  code
           RADCODE    82738400 00000AF4 1d5e15e4854435e9  code
           .code      82739000 00000009 3e7077fd2f66d689  code
           BINKBSS    82740000 00005FE8 f6a17ae06fa32d6c  zeros
           .data      82746000 025BD985 93c121e8c9869c5f
           .tls       84D03A00 00000039 65a16cb7861335d5  zeros
           .XBMOVIE   84D03C00 0000000C 2a44b8f1c527ae2c
           BINKDATA   84D03E00 00002C10 ca2072ed70de05e4
           RADDATA    84D06C00 00000024 3b3704cbeeba3e1a
           .XEXID     84D06E00 00000004 df3f619804a92fdb  zeros
           .idata     84D10000 0000052C 56abd9fe3e68defd
           .XBLD      84D20000 00000120 934d35bcaad9a590
           .reloc     84D20200 00067E00 caaa0e0081ec569c
"""),
    _row("ghosts", 0x415608FC, "default.xex", "other", "6E412B07", 1, 1,
         "34650431b17876be90de561aea5d33dcc63ef7c485032eae1dd276f251eff2e8",
         "793ad6b012b7aeaa35fd35bd1ec6065a076082f9c792651583ed47174c3aba1c",
         """
           (headers)  82000000 00000600 06e6b7062573787d
           .rdata     82000600 000A5574 e4169c58d436b7c1
           .pdata     820A5C00 00025AB0 f1b0d1ede70d69e7
           BINKCONS   820CB800 00004960 09cdf0fd63bf9199
           .const     820D0200 00000002 96a296d224f285c6  zeros
           .text      820E0000 0058BE2C c3f6ac37f04841e3  code
           .interpr   8266C000 000099C4 469a9d2f5c8990d4  code
           BINK       82675A00 0002B318 013fc26683403710  code
           RADCODE    826A0E00 00000AF4 82a166d39adb2e6b  code
           .code      826A1A00 00000009 3e7077fd2f66d689  code
           BINKBSS    826B0000 00005FE8 f6a17ae06fa32d6c  zeros
           .data      826B6000 01D88465 cf397c08f5359b31
           .tls       8443E600 0000002D 8a1020634191c27b  zeros
           .XBMOVIE   8443E800 0000000C 2a44b8f1c527ae2c
           BINKDATA   8443EA00 00002C10 e9e2237dbc3b6b63
           RADDATA    84441800 00000024 3b3704cbeeba3e1a
           .XEXID     84441A00 00000004 df3f619804a92fdb  zeros
           .idata     84450000 00000464 23a9d248b2b71bed
           .XBLD      84460000 000000F0 6f3aabf34888836f
           .reloc     84460200 0006C1E8 7e2e708d01c94362
"""),
)


def _shared():
    """The (size, digest) of the sections that the supported executables of more than one game have: a
    library's data (Bink's) is the same in each of them and says nothing of which game an executable is."""
    seen = {}
    for row in KNOWN:
        for _, _, size, _, digest in row[9]:
            seen.setdefault((size, digest), set()).add(row[1])
    return {key for key, titles in seen.items() if len(titles) > 1}


SHARED = _shared()

TITLES = {
    0x41560817: "Call of Duty: Modern Warfare 2",
    0x415608CB: "Call of Duty: Modern Warfare 3",
    0x415607E6: "Call of Duty 4: Modern Warfare",
    0x4156081C: "Call of Duty: World at War",
    0x41560855: "Call of Duty: Black Ops",
    0x41560914: "Call of Duty: Advanced Warfare",
    0x4156091D: "Call of Duty: Black Ops III",
    0x415608FC: "Call of Duty: Ghosts",
}

KINDS = {
    "disc": "supported disc's",
    "update": "supported title update's",
    "other": "known (not taken by the app)",
}

ROLES = {"default.xex": "campaign", "default_mp.xex": "multiplayer", "default_zm.xex": "zombies"}

# ---------------------------------------------------------------------------------------------------------
# AES-128, decryption only: an XEX's session key is encrypted with the retail key, and its image with the
# session key (CBC, an empty IV). In table form, about a megabyte a second.
# ---------------------------------------------------------------------------------------------------------


def _sboxes():
    sbox = [0] * 256
    p = q = 1
    while True:
        p = p ^ ((p << 1) & 0xFF) ^ (0x1B if p & 0x80 else 0)
        q ^= q << 1
        q ^= q << 2
        q ^= q << 4
        q &= 0xFF
        if q & 0x80:
            q ^= 0x09
        x = q ^ ((q << 1 | q >> 7) & 0xFF) ^ ((q << 2 | q >> 6) & 0xFF) ^ ((q << 3 | q >> 5) & 0xFF) ^ ((q << 4 | q >> 4) & 0xFF)
        sbox[p] = (x ^ 0x63) & 0xFF
        if p == 1:
            break
    sbox[0] = 0x63
    inverse = [0] * 256
    for i, v in enumerate(sbox):
        inverse[v] = i
    return sbox, inverse


SBOX, INVERSE = _sboxes()


def _doubled(a):
    return ((a << 1) ^ 0x11B) & 0xFF if a & 0x80 else a << 1


def _times(a, b):
    r = 0
    while b:
        if b & 1:
            r ^= a
        a = _doubled(a)
        b >>= 1
    return r


def _decryption_tables():
    t0 = []
    for x in range(256):
        s = INVERSE[x]
        t0.append((_times(s, 14) << 24) | (_times(s, 9) << 16) | (_times(s, 13) << 8) | _times(s, 11))

    def rotate(word, n):
        return ((word >> n) | (word << (32 - n))) & 0xFFFFFFFF

    return t0, [rotate(w, 8) for w in t0], [rotate(w, 16) for w in t0], [rotate(w, 24) for w in t0]


TD0, TD1, TD2, TD3 = _decryption_tables()


def _round_keys(key):
    words = list(struct.unpack(">4I", key))
    rcon = 1
    for i in range(4, 44):
        t = words[i - 1]
        if i % 4 == 0:
            t = ((t << 8) | (t >> 24)) & 0xFFFFFFFF
            t = (SBOX[t >> 24] << 24) | (SBOX[(t >> 16) & 255] << 16) | (SBOX[(t >> 8) & 255] << 8) | SBOX[t & 255]
            t ^= rcon << 24
            rcon = _doubled(rcon)
        words.append(words[i - 4] ^ t)
    # The equivalent inverse cipher: the rounds backwards, InvMixColumns on all but the first and the last.
    out = []
    for r in range(10, -1, -1):
        group = words[4 * r:4 * r + 4]
        if 0 < r < 10:
            group = [TD0[SBOX[w >> 24]] ^ TD1[SBOX[(w >> 16) & 255]] ^ TD2[SBOX[(w >> 8) & 255]] ^ TD3[SBOX[w & 255]]
                     for w in group]
        out.extend(group)
    return out


def cbc_decrypt(key, data, iv=bytes(16)):
    """AES-128 in CBC mode of `data` (whole blocks) with `key` (16 bytes); no padding is taken off."""
    if len(key) != 16 or len(iv) != 16 or len(data) % 16:
        raise ValueError("AES-128 takes a 16-byte key and whole blocks")
    k = _round_keys(key)
    t0, t1, t2, t3, inv = TD0, TD1, TD2, TD3, INVERSE
    out = bytearray()
    p0, p1, p2, p3 = struct.unpack(">4I", iv)
    # A megabyte at a time: the unpacked words of a whole executable are a hundred megabytes of integers.
    for start in range(0, len(data), CHUNK):
        chunk = data[start:start + CHUNK]
        blocks = len(chunk) // 16
        words = struct.unpack(">%dI" % (blocks * 4), chunk)
        done = [0] * (blocks * 4)
        for b in range(blocks):
            i = b * 4
            c0, c1, c2, c3 = words[i], words[i + 1], words[i + 2], words[i + 3]
            s0 = c0 ^ k[0]
            s1 = c1 ^ k[1]
            s2 = c2 ^ k[2]
            s3 = c3 ^ k[3]
            o = 4
            for _ in range(9):
                u0 = t0[s0 >> 24] ^ t1[(s3 >> 16) & 255] ^ t2[(s2 >> 8) & 255] ^ t3[s1 & 255] ^ k[o]
                u1 = t0[s1 >> 24] ^ t1[(s0 >> 16) & 255] ^ t2[(s3 >> 8) & 255] ^ t3[s2 & 255] ^ k[o + 1]
                u2 = t0[s2 >> 24] ^ t1[(s1 >> 16) & 255] ^ t2[(s0 >> 8) & 255] ^ t3[s3 & 255] ^ k[o + 2]
                u3 = t0[s3 >> 24] ^ t1[(s2 >> 16) & 255] ^ t2[(s1 >> 8) & 255] ^ t3[s0 & 255] ^ k[o + 3]
                s0, s1, s2, s3 = u0, u1, u2, u3
                o += 4
            r0 = ((inv[s0 >> 24] << 24) | (inv[(s3 >> 16) & 255] << 16) | (inv[(s2 >> 8) & 255] << 8) | inv[s1 & 255]) ^ k[40]
            r1 = ((inv[s1 >> 24] << 24) | (inv[(s0 >> 16) & 255] << 16) | (inv[(s3 >> 8) & 255] << 8) | inv[s2 & 255]) ^ k[41]
            r2 = ((inv[s2 >> 24] << 24) | (inv[(s1 >> 16) & 255] << 16) | (inv[(s0 >> 8) & 255] << 8) | inv[s3 & 255]) ^ k[42]
            r3 = ((inv[s3 >> 24] << 24) | (inv[(s2 >> 16) & 255] << 16) | (inv[(s1 >> 8) & 255] << 8) | inv[s0 & 255]) ^ k[43]
            done[i] = r0 ^ p0
            done[i + 1] = r1 ^ p1
            done[i + 2] = r2 ^ p2
            done[i + 3] = r3 ^ p3
            p0, p1, p2, p3 = c0, c1, c2, c3
        out += struct.pack(">%dI" % (blocks * 4), *done)
    return bytes(out)


# ---------------------------------------------------------------------------------------------------------
# The retail key: never written in this file, never printed.
# ---------------------------------------------------------------------------------------------------------

HERE = os.path.dirname(os.path.abspath(__file__))
KEY_SOURCES = ("XEX_RETAIL_KEY", "XEX_RETAIL_KEY_FILE", "XenonRecomp/XenonUtils/xex.h", "runtime/install/xex.cpp")


def _key_of(text):
    digits = re.sub(r"0[xX]|[\s,:;{}]", "", text)
    return bytes.fromhex(digits) if re.fullmatch(r"[0-9a-fA-F]{32}", digits) else None


def retail_key():
    """The key as 16 bytes, or None when it is nowhere this looks (KEY_SOURCES)."""
    value = os.environ.get("XEX_RETAIL_KEY")
    if value and _key_of(value):
        return _key_of(value)
    path = os.environ.get("XEX_RETAIL_KEY_FILE")
    if path:
        try:
            with open(path, encoding="utf-8", errors="replace") as handle:
                key = _key_of(handle.read())
        except OSError:
            key = None
        if key:
            return key
    roots = [os.environ.get("XENON_RECOMP"), os.path.join(HERE, "..", "XenonRecomp"), "XenonRecomp"]
    sources = [(os.path.join(r, "XenonUtils", "xex.h"), r"Xex2RetailKey\s*\[[^\]]*\]\s*=\s*\{([^}]*)\}") for r in roots if r]
    sources.append((os.path.join(HERE, "..", "runtime", "install", "xex.cpp"), r"kRetailKey\s*=\s*\{([^}]*)\}"))
    for path, pattern in sources:
        try:
            with open(path, encoding="utf-8", errors="replace") as handle:
                found = re.search(pattern, handle.read())
        except OSError:
            continue
        key = _key_of(found.group(1)) if found else None
        if key:
            return key
    return None


# ---------------------------------------------------------------------------------------------------------
# XEX2, as tools/xexinfo.py and runtime/install/xex.cpp read it.
# ---------------------------------------------------------------------------------------------------------

RESOURCE_INFO = 0x000002FF
FILE_FORMAT_INFO = 0x000003FF
DELTA_PATCH = 0x000005FF
ENTRY_POINT = 0x00010100
ORIGINAL_PE_NAME = 0x000183FF
EXECUTION_INFO = 0x00040006
GAME_RATINGS = 0x00040310
MULTIDISC_MEDIA_IDS = 0x000406FF
ALTERNATE_TITLE_IDS = 0x000407FF
ENCRYPTION = {0: "none", 1: "normal (AES-128)"}
COMPRESSION = {0: "none", 1: "basic (raw blocks)", 2: "normal (LZX)", 3: "delta (a patch)"}
PAGE = 0x10000          # what the console loads an image in, and what two images are compared by here
CHUNK = 1 << 20        # what AES decrypts at a time
EVIDENCE = 64          # a section of fewer bytes is not evidence of what an executable is (evidence())
LIMIT = 1 << 27         # a file this large or larger is looked at as a disc image first, and not read whole
CONTENT_TYPES = {       # of an Xbox 360 content package, by public documentation
    0x00000001: "saved game", 0x00000002: "downloadable content", 0x00003000: "installed game",
    0x00007000: "Games on Demand", 0x00080000: "game demo", 0x000B0000: "title update", 0x000D0000: "arcade title",
}
DISC_BASES = (0x0, 0xFD90000, 0x2080000, 0x18300000, 0x18310000)   # where the game partition starts (DiscImage.kt)
SECTOR = 2048
MAGIC = b"MICROSOFT*XBOX*MEDIA"
PACKAGES = (b"LIVE", b"PIRS", b"CON ")


def u32(data, at):
    return struct.unpack_from(">I", data, at)[0]


def u16(data, at):
    return struct.unpack_from(">H", data, at)[0]


def hex8(value):
    return "%08X" % value


def plain(text):
    """Text a console of any code page can print: what is not ASCII (a Chinese title's name) as \\u escapes."""
    return text.encode("ascii", "backslashreplace").decode("ascii")


def version_text(value):
    return "%d (%d.%d.%d.%d)" % (value, value >> 28, (value >> 24) & 15, (value >> 8) & 0xFFFF, value & 0xFF)


def region_text(flags):
    if flags == 0xFFFFFFFF:
        return "%s (all)" % hex8(flags)
    parts = []
    for i, name in enumerate(("NTSC-U", "NTSC-J", "PAL", "other")):
        byte = (flags >> (8 * i)) & 0xFF
        if byte:
            parts.append(name if byte == 0xFF else "%s %02X" % (name, byte))
    return "%s (%s)" % (hex8(flags), ", ".join(parts) or "none")


def role_of(name):
    return ROLES.get(re.split(r"[:/\\]", name)[-1].lower())


class NotXex(Exception):
    """What was given is not an XEX2 file; the message says what it looks like."""


class Xex:
    """The header of an XEX2 file: what is read without any key."""

    def __init__(self, data):
        if data[:4] != b"XEX2":
            raise NotXex(describe_other(data))
        if len(data) < 0x18:
            raise NotXex("an XEX2 header that is cut short or damaged")
        self.data = data
        self.flags, self.data_offset, _, self.security, count = struct.unpack_from(">IIIII", data, 4)
        if count > 256 or 0x18 + count * 8 > len(data) or self.security + 0x180 > len(data):
            raise NotXex("an XEX2 header that is cut short or damaged")
        self.headers = {}
        for i in range(count):
            key, value = struct.unpack_from(">II", data, 0x18 + i * 8)
            self.headers[key] = value
        s = self.security
        self.image_size = u32(data, s + 4)
        self.load_address = u32(data, s + 272)
        self.file_key = data[s + 336:s + 352]
        self.region = u32(data, s + 376)
        self.allowed_media = u32(data, s + 380)
        self.encryption = self.compression = None
        self.blocks = []
        if FILE_FORMAT_INFO in self.headers:
            at = self.headers[FILE_FORMAT_INFO]
            size, self.encryption, self.compression = u32(data, at), u16(data, at + 4), u16(data, at + 6)
            if self.compression == 1:
                self.blocks = [struct.unpack_from(">II", data, at + 8 + i * 8) for i in range((size - 8) // 8)]
        self.media_id = self.version = self.base_version = self.title_id = self.disc = self.discs = None
        if EXECUTION_INFO in self.headers:
            at = self.headers[EXECUTION_INFO]
            self.media_id, self.version, self.base_version, self.title_id = struct.unpack_from(">IIII", data, at)
            self.disc, self.discs = data[at + 18], data[at + 19]
        self.patch = None
        if DELTA_PATCH in self.headers:
            at = self.headers[DELTA_PATCH]
            self.patch = (u32(data, at + 8), u32(data, at + 4))      # the version it is for, the version it makes

    def optional(self, key, size=None):
        """The bytes of an optional header kept at an offset: `size` of them, or what its own first word says."""
        at = self.headers.get(key)
        if at is None or at + 4 > len(self.data):
            return None
        length = size if size is not None else u32(self.data, at)
        return self.data[at:at + length]

    def pe_name(self):
        raw = self.optional(ORIGINAL_PE_NAME)
        return plain(raw[4:].split(b"\0")[0].decode("latin-1")) if raw else None

    def entry_point(self):
        return self.headers.get(ENTRY_POINT)

    def ratings(self):
        """The 64 bytes of age ratings, without the unused 0xFF ones at their end."""
        raw = self.optional(GAME_RATINGS, 64)
        return raw.rstrip(b"\xff").hex().upper() if raw and len(raw) == 64 else None

    def disc_set(self):
        raw = self.optional(MULTIDISC_MEDIA_IDS)
        return [raw[4 + i:8 + i].hex().upper() for i in range(0, len(raw) - 4, 4)] if raw and len(raw) > 4 else []

    def alternate_titles(self):
        raw = self.optional(ALTERNATE_TITLE_IDS)
        return [hex8(u32(raw, 4 + i)) for i in range(0, len(raw) - 4, 4)] if raw and len(raw) > 4 else []

    def resources(self):
        """[(name, address, size)] of the resources the header names (a title's SPA is one, named by its title id)."""
        raw = self.optional(RESOURCE_INFO)
        found = []
        for at in range(4, (len(raw) if raw else 0) - 15, 16):
            found.append((plain(raw[at:at + 8].split(b"\0")[0].decode("latin-1")), u32(raw, at + 8), u32(raw, at + 12)))
        return found

    def unpackable(self):
        """None when the image can be unpacked here, else why not."""
        if self.encryption not in (0, 1):
            return "an encryption this tool does not know (%s)" % self.encryption
        if self.compression not in (0, 1):
            return "compression %s, which this tool does not unpack" % COMPRESSION.get(self.compression, self.compression)
        return None

    def image(self, key):
        """The image as the console loads it, decrypted and decompressed. Raises ValueError with the reason it cannot."""
        why = self.unpackable()
        if why:
            raise ValueError(why)
        payload = self.data[self.data_offset:]
        if self.encryption == 1:
            if key is None:
                raise ValueError("the image is encrypted and the retail key was not found")
            session = cbc_decrypt(key, self.file_key)
            padding = (-len(payload)) % 16
            payload = cbc_decrypt(session, payload + bytes(padding))[:len(payload)]
        if self.compression == 0:
            image = payload
        else:
            out = bytearray()
            at = 0
            for data_size, zero_size in self.blocks:
                if at + data_size > len(payload):
                    raise ValueError("the file is shorter than its compression blocks say")
                out += payload[at:at + data_size]
                at += data_size
                out += bytes(zero_size)
            image = bytes(out)
        if image[:2] != b"MZ":
            raise ValueError("it did not decrypt to an executable (the key is not this file's, or the file is damaged)")
        return image


def describe_other(data):
    """A sentence for something that is not an XEX2 file."""
    head = data[:4]
    if head in PACKAGES:
        return "an Xbox 360 content package (%s)" % head.decode("ascii").strip()
    if head[:2] == b"MZ":
        return "a PE executable, not an XEX"
    if head == b"XEX1":
        return "an XEX1 file (an early console kind), which this does not read"
    return "not an XEX2 file (it starts with %s)" % (head.hex() or "nothing")


def package_header(data):
    """The header of an Xbox 360 content package (LIVE, PIRS, CON: tools/stfs.py); None for anything else."""
    if data[:4] not in PACKAGES or len(data) < 0x500:
        return None
    return {
        "kind": data[:4].decode("ascii").strip(), "content": u32(data, 0x344), "media": u32(data, 0x354),
        "version": u32(data, 0x358), "base": u32(data, 0x35C), "title": u32(data, 0x360),
        "name": plain(data[0x411:0x491].decode("utf-16-be", "ignore").split("\0")[0]),
    }


def pe_sections(image):
    """(image base, [(name, address, virtual size, code)]) of a PE image: an XEX's image is the PE laid out."""
    if len(image) < 0x40:
        raise ValueError("the image is too short to be a PE")
    pe = struct.unpack_from("<I", image, 0x3C)[0]
    if image[pe:pe + 4] != b"PE\0\0" or pe + 24 + 28 + 4 > len(image):
        raise ValueError("the image has no PE header")
    count = struct.unpack_from("<H", image, pe + 6)[0]
    optional = struct.unpack_from("<H", image, pe + 20)[0]
    base = struct.unpack_from("<I", image, pe + 24 + 28)[0]
    if pe + 24 + optional + count * 40 > len(image):
        raise ValueError("the image's section table is cut short")
    out = []
    for i in range(count):
        at = pe + 24 + optional + i * 40
        name = plain(image[at:at + 8].rstrip(b"\0").decode("latin-1"))
        size, rva = struct.unpack_from("<II", image, at + 8)
        characteristics = struct.unpack_from("<I", image, at + 36)[0]
        out.append((name, base + rva, size, bool(characteristics & 0x20)))
    return base, out


def section_rows(image, base, sections):
    """[(name, address, size, note, first 16 digits of the SHA-256)] for the bytes of each section in the image,
    the headers before the first section being the first row; the note is "code" for a section with code and
    "zeros" for one that holds nothing else. A section the image's end cuts (the PE keeps .reloc's size and
    the image does not keep its bytes) counts as far as the image goes."""
    view = memoryview(image)
    first = min([a - base for _, a, _, _ in sections] + [len(image)])
    rows = [("(headers)", base, first, "", hashlib.sha256(view[:first]).hexdigest()[:16])]
    for name, address, size, code in sections:
        start = min(address - base, len(image))
        got = min(size, len(image) - start)
        note = "code" if code else "zeros" if got and image.count(b"\0", start, start + got) == got else ""
        rows.append((name, address, got, note, hashlib.sha256(view[start:start + got]).hexdigest()[:16]))
    return rows


class Source:
    """Something the player gave: a file read whole when it is an executable, else its first 64 KB and its hash."""

    def __init__(self, label, size, sha256, data, problem=None):
        self.label, self.size, self.sha256, self.data, self.problem = label, size, sha256, data, problem


def read_source(path, label=None):
    """The Source of a file: whole when it is an XEX2 under LIMIT, otherwise its head (a package, a patch's
    header or anything else), hashed whole unless it is too large to be one of those."""
    label = label or path
    size = os.path.getsize(path)
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        head = handle.read(0x10000)
        digest.update(head)
        if head[:4] == b"XEX2" and size < LIMIT:
            rest = handle.read()
            digest.update(rest)
            return Source(label, size, digest.hexdigest(), head + rest)
        if size >= LIMIT:
            return Source(label, size, None, head)
        for chunk in iter(lambda: handle.read(1 << 22), b""):
            digest.update(chunk)
    return Source(label, size, digest.hexdigest(), head)


def disc_executables(path):
    """[(name, bytes)] for the .xex files at the root of the XDVDFS image at `path` (DiscImage.kt reads the
    same folder); None when the file is no such image."""
    with open(path, "rb") as image:
        size = os.fstat(image.fileno()).st_size
        for base in DISC_BASES:
            if base + 33 * SECTOR > size:
                continue
            image.seek(base + 32 * SECTOR)
            volume = image.read(0x20)
            if volume[:20] == MAGIC:
                break
        else:
            return None
        root, length = struct.unpack_from("<II", volume, 0x14)
        if not 0 < length <= 1 << 24 or base + root * SECTOR + length > size:
            return None
        image.seek(base + root * SECTOR)
        table = image.read(length)
        found, pending, seen = [], [0], set()
        while pending:
            at = pending.pop() * 4
            if at in seen or at + 14 > len(table):
                continue
            seen.add(at)
            left, right, sector, file_size, attributes, name_length = struct.unpack_from("<HHIIBB", table, at)
            if left == 0xFFFF or at + 14 + name_length > len(table):
                continue
            pending += [n for n in (left, right) if n]
            name = table[at + 14:at + 14 + name_length].decode("latin-1")
            if not attributes & 0x10 and name.lower().endswith(".xex") and file_size < LIMIT:
                found.append((name, sector, file_size))
        out = []
        for name, sector, file_size in sorted(found, key=lambda f: f[0].lower())[:8]:
            if base + sector * SECTOR + file_size > size:
                continue
            image.seek(base + sector * SECTOR)
            out.append((name, image.read(file_size)))
        return out


def sources(arguments, say):
    """The Sources for what the player gave: files, folders with .xex files in them, and disc images."""
    out = []
    for argument in arguments:
        if os.path.isdir(argument):
            names = sorted(n for n in os.listdir(argument) if n.lower().endswith((".xex", ".xexp")))
            for name in names:
                out.append(read_source(os.path.join(argument, name)))
            if not names:
                out.append(Source(argument, 0, None, b"", "no .xex file in this folder (a Games on Demand folder holds a "
                                  "header file and a .data folder: give the header file)"))
            continue
        try:
            with open(argument, "rb") as handle:
                head = handle.read(4)
            if head != b"XEX2" and head not in PACKAGES:
                say("looking for executables in %s ..." % argument)
                executables = disc_executables(argument)
                if executables is not None:
                    for name, data in executables:
                        out.append(Source("%s:%s" % (os.path.basename(argument), name), len(data), hashlib.sha256(data).hexdigest(), data))
                    if not executables:
                        out.append(Source(argument, 0, None, b"", "a disc image with no .xex file at its root"))
                    continue
            out.append(read_source(argument))
        except OSError as error:
            out.append(Source(argument, 0, None, b"", "cannot be read: %s" % (error.strerror or error)))
    return out


class Executable:
    """One executable read: its header, hashes and, when it can be unpacked, its image and sections."""

    def __init__(self, source, key, say):
        self.label, self.size, self.sha256 = source.label, source.size, source.sha256
        self.xex = self.package = self.other = self.image = self.image_sha256 = self.base = self.unread = None
        self.sections = []
        self.resource_rows = []
        try:
            self.xex = Xex(source.data)
        except NotXex as error:
            self.other = str(error)
            self.package = package_header(source.data)
            return
        x = self.xex
        if x.patch:
            self.unread = "this is a delta patch, not an executable"
            return
        self.unread = x.unpackable()
        if not self.unread and x.encryption == 1 and key is None:
            self.unread = "the retail key was not found (looked in %s)" % ", ".join(KEY_SOURCES)
        if self.unread:
            return
        say("reading %s: %s ..." % (self.label, "decrypting %.1f MB" % (len(source.data) / 1e6) if x.encryption == 1 else "unpacking"))
        try:
            self.image = x.image(key)
            self.base, parsed = pe_sections(self.image)
        except ValueError as error:
            self.unread, self.image = str(error), None
            return
        self.image_sha256 = hashlib.sha256(self.image).hexdigest()
        self.sections = section_rows(self.image, self.base, parsed)
        for name, address, size in x.resources():
            start = address - self.base
            body = self.image[start:start + size] if 0 <= start < len(self.image) else b""
            self.resource_rows.append((name, address, size, hashlib.sha256(body).hexdigest()[:16] if body else "outside the image"))


# ---------------------------------------------------------------------------------------------------------
# The report: what the executable says, and which of KNOWN it is.
# ---------------------------------------------------------------------------------------------------------


def evidence(size, note, digest):
    """Whether a section says anything about what an executable is: sections of a few bytes (a format's
    constants), of zeros, and those the executables of several games share are the same in all of them."""
    return size >= EVIDENCE and note != "zeros" and (size, digest) not in SHARED


def rank(executable):
    """The rows of KNOWN ordered by how much of this executable they share: [(row, same sections, whether the
    sections with code are the same, bytes in the same sections)], the closest first."""
    mine = [(name, size, note, digest) for name, _, size, note, digest in executable.sections]
    code_mine = sorted((size, digest) for _, size, note, digest in mine if note == "code" and size >= EVIDENCE)
    ranked = []
    for row in KNOWN:
        theirs = {(size, digest) for _, _, size, note, digest in row[9] if evidence(size, note, digest)}
        same = [m for m in mine if evidence(m[1], m[2], m[3]) and (m[1], m[3]) in theirs]
        code_theirs = sorted((size, digest) for _, _, size, note, digest in row[9] if note == "code" and size >= EVIDENCE)
        ranked.append((row, same, bool(code_mine) and code_mine == code_theirs, sum(m[1] for m in same)))
    ranked.sort(key=lambda r: (r[2], len(r[1]), r[3]), reverse=True)
    return ranked


def describe(row):
    return "%s %s (%s %s)" % (KINDS[row[3]], row[0], row[2], role_of(row[2]) or "")


def match_lines(e):
    """Which supported executable this is, or is closest to."""
    out = []
    x = e.xex
    exact = [row for row in KNOWN if row[7] == e.sha256]
    for row in exact:
        out.append("match      the same file as the %s" % describe(row))
    if exact and not e.image_sha256:
        return out
    if e.image_sha256:
        same_image = [row for row in KNOWN if row[8] == e.image_sha256 and row not in exact]
        for row in same_image:
            out.append("match      the same image as the %s: only the XEX header around it differs" % describe(row))
        if exact or same_image:
            return out
        ranked = rank(e)
        if not ranked or not ranked[0][1]:
            out.append("closest    no section of this executable is identical to one of the supported executables'")
            return out
        counted = [s for s in e.sections if evidence(s[2], s[3], s[4])]
        total = sum(s[2] for s in counted)
        shown = 0
        for row, same, code_same, size in ranked:
            if (code_same, len(same), size) != (ranked[0][2], len(ranked[0][1]), ranked[0][3]) or shown == 3:
                break
            shown += 1
            names = {s[0] for s in same}
            out.append("closest    the %s: %d of %d sections identical (%.0f%% of the bytes)" % (
                describe(row), len(same), len(counted), 100.0 * size / max(total, 1)))
            out.append("           identical: %s" % " ".join(s[0] for s in same))
            out.append("           differ:    %s" % (" ".join(s[0] for s in counted if s[0] not in names) or "none"))
        if ranked[0][2]:
            out.append("verdict    every section with code is identical to the supported executable's; what differs "
                       "is the header or data")
        else:
            out.append("verdict    the code sections differ from every supported executable's")
        return out
    for row in KNOWN:
        if row[1] != x.title_id or row[3] == "other":
            continue
        equal = [n for n, mine, theirs in (("media id", x.media_id, int(row[4], 16)), ("version", x.version, row[5]),
                                          ("base version", x.base_version, row[6])) if mine == theirs]
        if equal:
            out.append("closest    header fields equal to the %s: %s" % (describe(row), ", ".join(equal)))
    return out


def section_line(name, address, size, note, digest):
    """A section's line of the report, which a row of KNOWN holds as it is."""
    return "           %-10s %s %s %s%s" % (name, hex8(address), hex8(size), digest, "  " + note if note else "")


def report_lines(e):
    """The report of one executable, as lines."""
    out = ["file       %s  (%s bytes)" % (plain(e.label), format(e.size, ","))]
    if e.sha256:
        out.append("sha256     %s" % e.sha256)
    x = e.xex
    if x is None:
        out.append("kind       %s" % e.other)
        p = e.package
        if p:
            out.append("package    %s, content type %08X (%s), title id %s%s" % (
                p["kind"], p["content"], CONTENT_TYPES.get(p["content"], "another kind"), hex8(p["title"]),
                " (%s)" % TITLES[p["title"]] if p["title"] in TITLES else ""))
            out.append("           media id %s, version %d, base version %d, \"%s\"" % (
                hex8(p["media"]), p["version"], p["base"], p["name"]))
            if p["content"] == 0x7000:
                out.append("not read   this is a Games on Demand header: the game is in the .data folder beside it, "
                           "and the executable inside is not read by this tool")
            elif p["content"] == 0xB0000:
                out.append("not read   a title update: the patch files inside it (.xexp) are not read by this tool")
        for row in KNOWN:
            if e.sha256 and row[7] == e.sha256:
                out.append("match      the same file as the %s" % describe(row))
        return out
    out.append("format     XEX2, encryption %s, compression %s" % (
        ENCRYPTION.get(x.encryption, x.encryption), COMPRESSION.get(x.compression, x.compression)))
    out.append("region     %s, allowed media %s" % (region_text(x.region), hex8(x.allowed_media)))
    if x.patch:
        out.append("patch      a delta patch for version %s, which makes version %s" % (
            version_text(x.patch[0]), version_text(x.patch[1])))
        out.append("not read   %s" % e.unread)
        return out
    out.append("title id   %s%s" % (hex8(x.title_id), " (%s)" % TITLES[x.title_id] if x.title_id in TITLES else ""))
    out.append("media id   %s" % hex8(x.media_id))
    out.append("version    %s, base version %s, disc %d of %d" % (version_text(x.version), x.base_version, x.disc, x.discs))
    extra = []
    if x.pe_name():
        extra.append("built as %s" % x.pe_name())
    if x.entry_point():
        extra.append("entry %s" % hex8(x.entry_point()))
    extra.append("image %s bytes at %s" % (format(x.image_size, ","), hex8(x.load_address)))
    out.append("           " + ", ".join(extra))
    if x.ratings():
        out.append("ratings    %s" % x.ratings())
    if x.disc_set():
        out.append("disc set   media ids %s" % ", ".join(x.disc_set()))
    if x.alternate_titles():
        out.append("alt titles %s" % ", ".join(x.alternate_titles()))
    if e.unread:
        out.append("not read   the image and its sections: %s" % e.unread)
    else:
        out.append("image      %s bytes, sha256 %s" % (format(len(e.image), ","), e.image_sha256))
        out.append("sections   %-10s %-8s %-8s %s" % ("name", "address", "size", "sha256 (first 16 digits)"))
        for name, address, size, note, digest in e.sections:
            out.append(section_line(name, address, size, note, digest))
        for name, address, size, digest in e.resource_rows:
            out.append("resource   %-8s at %s, %s bytes, %s" % (name, hex8(address), format(size, ","), digest))
    out.extend(match_lines(e))
    return out


def compare_lines(first, other):
    """How `other` differs from `first`; both executables' images were read."""
    a, b = first, other
    out = ["compare    %s with %s" % (plain(b.label), plain(a.label))]
    fields = [("title id", hex8(a.xex.title_id), hex8(b.xex.title_id)), ("media id", hex8(a.xex.media_id), hex8(b.xex.media_id)),
              ("version", a.xex.version, b.xex.version), ("base version", a.xex.base_version, b.xex.base_version),
              ("region", hex8(a.xex.region), hex8(b.xex.region)),
              ("image size", format(len(a.image), ","), format(len(b.image), ",")),
              ("ratings", a.xex.ratings(), b.xex.ratings()),
              ("entry", hex8(a.xex.entry_point() or 0), hex8(b.xex.entry_point() or 0))]
    out.append("           header fields that differ: %s" % ("; ".join("%s %s / %s" % f for f in fields if f[1] != f[2]) or "none"))
    theirs = {s[0]: s for s in a.sections}
    cells = []
    for name, _, size, note, digest in b.sections:
        mine = theirs.get(name)
        if mine is None:
            cells.append("%s only in %s" % (name, plain(b.label)))
        elif (mine[2], mine[4]) != (size, digest):
            cells.append("%s%s%s" % (name, " (code)" if note == "code" else "", "" if mine[2] == size else " (%X bytes against %X)" % (size, mine[2])))
    cells += ["%s only in %s" % (n, plain(a.label)) for n in theirs if n not in {s[0] for s in b.sections}]
    out.append("           sections that differ: %s" % (", ".join(cells) or "none"))
    pages = max(len(a.image), len(b.image)) // PAGE + 1
    differing = [i for i in range(pages) if a.image[i * PAGE:(i + 1) * PAGE] != b.image[i * PAGE:(i + 1) * PAGE]]
    if differing:
        out.append("           64 KB pages identical: %d of %d (%.0f%%); those that differ lie between %s and %s" % (
            pages - len(differing), pages, 100.0 * (pages - len(differing)) / pages,
            hex8(a.base + differing[0] * PAGE), hex8(a.base + (differing[-1] + 1) * PAGE)))
    else:
        out.append("           64 KB pages identical: all %d" % pages)
    return out


def table_row(e):
    """A row of KNOWN for an executable that was read, as the source text to put in the table by hand."""
    x = e.xex
    lines = ["    _row(\"?\", 0x%08X, \"%s\", \"?\", \"%s\", %d, %d," % (
        x.title_id, re.split(r"[:/\\]", e.label)[-1], hex8(x.media_id), x.version, x.base_version),
             "         \"%s\"," % e.sha256, "         \"%s\"," % e.image_sha256, "         \"\"\""]
    lines += [section_line(*row) for row in e.sections]
    lines.append("\"\"\"),")
    return "\n".join(lines)


def main(argv):
    arguments = [a for a in argv if not a.startswith("--")]
    options = [a for a in argv if a.startswith("--")]
    if "--help" in options or not arguments or set(options) - {"--table"}:
        print(__doc__)
        return 0 if "--help" in options else 2
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(errors="backslashreplace")

    def say(text):
        print(text, file=sys.stderr, flush=True)

    key = retail_key()
    status = 0
    read = []
    print("exe_report %d" % REPORT)
    for source in sources(arguments, say):
        print()
        if source.problem:
            print("file       %s\nnot read   %s" % (plain(source.label), source.problem))
            status = 1
            continue
        executable = Executable(source, key, say)
        if "--table" in options:
            if executable.image is None:
                print("# %s: not read (%s)" % (plain(executable.label), executable.unread or executable.other))
                status = 1
            else:
                print("# %s" % plain(executable.label))
                print(table_row(executable))
            continue
        print("\n".join(report_lines(executable)))
        if executable.image is not None:
            read.append(executable)
    # A second default.xex is compared with the first; a default_mp.xex is not compared with a default.xex.
    firsts = {}
    for other in read:
        first = firsts.setdefault(role_of(other.label), other)
        if first is not other:
            print()
            print("\n".join(compare_lines(first, other)))
    return status


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
