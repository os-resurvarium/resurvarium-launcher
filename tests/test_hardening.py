"""The built binaries have ASLR, DEP and Control Flow Guard; the launcher loads its imports from System32 only."""
import os
import struct
import unittest

BUILD = os.environ.get('RESURVARIUM_BUILD', '')
HIGH_ENTROPY_VA, DYNAMIC_BASE, NX_COMPAT, GUARD_CF = 0x0020, 0x0040, 0x0100, 0x4000
LOAD_LIBRARY_SEARCH_SYSTEM32 = 0x800


def headers(path):
    """(DllCharacteristics, DependentLoadFlags or None) of a PE32+ file."""
    with open(path, 'rb') as file:
        data = file.read()
    pe = struct.unpack_from('<I', data, 0x3C)[0]
    optional = pe + 24
    assert struct.unpack_from('<H', data, optional)[0] == 0x20B, 'not a 64-bit PE'
    characteristics = struct.unpack_from('<H', data, optional + 70)[0]
    config_rva, config_size = struct.unpack_from('<II', data, optional + 112 + 10 * 8)
    count = struct.unpack_from('<H', data, pe + 6)[0]
    table = optional + struct.unpack_from('<H', data, pe + 20)[0]
    for index in range(count):
        size, address, _, raw = struct.unpack_from('<IIII', data, table + index * 40 + 8)
        if address <= config_rva < address + size and config_size >= 80:
            return characteristics, struct.unpack_from('<H', data, raw + config_rva - address + 78)[0]
    return characteristics, None


@unittest.skipUnless(BUILD, 'RESURVARIUM_BUILD is not set (ctest sets it)')
class Hardening(unittest.TestCase):
    def test_every_binary_has_aslr_dep_and_cfg(self):
        for name in ('ResurvariumLauncher.exe', os.path.join('proxy', 'vostok_scaleform.dll')):
            characteristics, _ = headers(os.path.join(BUILD, name))
            for flag, what in ((HIGH_ENTROPY_VA, 'high-entropy ASLR'), (DYNAMIC_BASE, 'ASLR'), (NX_COMPAT, 'DEP'),
                               (GUARD_CF, 'Control Flow Guard')):
                self.assertTrue(characteristics & flag, f'{name}: no {what}')

    def test_the_launcher_loads_its_imports_from_system32_only(self):
        _, flags = headers(os.path.join(BUILD, 'ResurvariumLauncher.exe'))
        self.assertEqual(flags, LOAD_LIBRARY_SEARCH_SYSTEM32)


class Sources(unittest.TestCase):
    def test_the_discord_pipe_lets_its_server_only_identify_the_launcher(self):
        """A program posing as Discord's pipe server must not act as the player (SQOS identification)."""
        with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src', 'app', 'discord.cpp'),
                  encoding='utf-8') as file:
            source = file.read()
        opened = source[source.index('discord-ipc-'):source.index('if (pipe == INVALID_HANDLE_VALUE)')]
        self.assertIn('SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION', opened)


if __name__ == '__main__':
    unittest.main()
