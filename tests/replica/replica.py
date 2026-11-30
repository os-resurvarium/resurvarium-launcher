"""A player's real game folder, rebuilt, and launchers 1.2.1 and this tree over it: the release checklist's replica test.

    build.bat --replica <the Survarium folder>
    (or, from a shell with the build tools: python tests/replica/replica.py --game <folder> --build build)

The folder the launcher builds its game folder from is made on the game's own drive like a real install: a hard link
to each of the game's files in <folder> (a second name: nothing in <folder> is written, renamed or opened for
writing), and beside and inside it what players keep there: project trees with paths over 260 characters, read-only
files, a .git folder with read-only objects, a 110 MB archive, a file another process holds open while a launcher
runs, non-Latin names, a junction and a symbolic link to a folder outside, empty folders, the player's own files at
the top and foreign folders inside game\\. Then
  b. launcher 1.2.1's update logic (built here from tag v1.2.1) runs over it at two starts,
  c. this tree's runs over what 1.2.1 left, then the runtime's self-test (no window) and runtime.cfg as Play writes
     them, then a second check,
  d. this tree's runs fresh over the same folder (a new player),
  f. this tree's uninstall removes both game folders,
  g. every test folder is removed.
Before and after every step the source's listing (path, size, time and attributes of each entry, the hash of every
foreign file and of some game files) and the folder outside must be the same; at the end every game file's link
count is what it was. Exit 0 when all holds.
"""
import argparse
import fnmatch
import hashlib
import os
import shutil
import stat
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, '..', '..'))
sys.path.insert(0, os.path.join(REPO, 'tools'))
import release  # noqa: E402  (the layout rule, read from src/app/layout.h)

OLD_TAG = 'v1.2.1'
RELEASED = 'v1.3.0'  # the released 1.3.0; its version commit when the tag is not in this clone
RELEASED_COMMIT = '642fdf5'
MARKER = 'resurvarium_replica_test.txt'  # the root is ours only with this file in it
SAMPLE = ('game/binaries/x64/survarium.exe', 'game/binaries/x64/vostok_scaleform.dll', 'launcher.cfg',
          'uninstall.sus', 'game/resources.53.db', 'game/resources.12.db')
LAUNCHER_OWN = release.LAYOUT
HOLD = r'''
import ctypes, sys
kernel = ctypes.WinDLL('kernel32', use_last_error=True)
kernel.CreateFileW.restype = ctypes.c_void_p
handle = kernel.CreateFileW(sys.argv[1], 0x80000000, 3, None, 3, 0x80, None)  # as an editor holds its file
print('held' if handle not in (None, ctypes.c_void_p(-1).value) else f'not held {ctypes.get_last_error()}', flush=True)
sys.stdin.read()
'''
failures = []


def expect(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what, flush=True)
    if not ok:
        failures.append(what)


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as file:
        file.write(data)


def read_only(path):
    os.chmod(path, stat.S_IREAD)


def sha256(path):
    digest = hashlib.sha256()
    with open(path, 'rb') as file:
        for chunk in iter(lambda: file.read(4 << 20), b''):
            digest.update(chunk)
    return digest.hexdigest()


def is_link(entry):
    return entry.is_symlink() or entry.is_junction()


def listing(folder, game_files, hashed=True):
    """{relative path: (kind, size, mtime, attributes[, link target | sha256])}, never following a link."""
    rows = {}

    def visit(path, relative):
        with os.scandir(path) as entries:
            for entry in entries:
                name = f'{relative}/{entry.name}' if relative else entry.name
                info = entry.stat(follow_symlinks=False)
                kind = 'link' if is_link(entry) else 'dir' if entry.is_dir(follow_symlinks=False) else 'file'
                # a folder's time is left out: NTFS updates it late; what a folder holds is listed entry by entry
                row = (kind, info.st_size if kind == 'file' else 0, info.st_mtime_ns if kind == 'file' else 0,
                       info.st_file_attributes)
                if kind == 'link':
                    row += (os.readlink(entry.path),)
                elif kind == 'file' and hashed and (name not in game_files or name in SAMPLE):
                    row += (sha256(entry.path),)
                rows[name] = row
                if kind == 'dir':
                    visit(entry.path, name)

    visit(folder, '')
    return rows


def empty_folders(folder):
    return [top for top, folders, names in os.walk(folder) if not folders and not names]


def files_in(folder):
    """The relative paths of every file in a folder ('/' between folders)."""
    found = set()
    for top, _, names in os.walk(folder):
        for name in names:
            found.add(os.path.relpath(os.path.join(top, name), folder).replace(os.sep, '/'))
    return found


def recorded(folder):
    path = os.path.join(folder, LAUNCHER_OWN['RECORD'])
    with open(path, encoding='utf-8') as file:
        return {line[5:].rstrip('\r\n') for line in file if line.startswith('file ')}


class Holder:
    """Another process that holds a file open, without sharing, while a launcher runs."""

    def __init__(self, path):
        self.path = path

    def __enter__(self):
        self.process = subprocess.Popen([sys.executable, '-I', '-c', HOLD, self.path], stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, text=True)
        line = self.process.stdout.readline().strip()
        expect(line == 'held', f'another process holds {os.path.basename(self.path)} open: {line}')
        return self

    def __exit__(self, *_):
        self.process.stdin.close()
        self.process.wait(30)


def run_driver(driver, *arguments):
    done = subprocess.run([driver, *arguments], capture_output=True, timeout=1800)
    lines = done.stdout.decode('utf-8', 'replace').splitlines()
    for line in lines:
        print('     | ' + (line if len(line) <= 400 else line[:200] + ' ... ' + line[-195:]))  # the error is at the end
    return done.returncode, lines


def build_old(build, driver_source, ref=OLD_TAG):
    """An older launcher's logic from its tag or commit, with this driver beside it (a tree that has its own driver keeps
    it). Needs the build tools in the environment."""
    tree = os.path.join(build, 'replica_' + ref)
    driver = os.path.join(tree, 'build', 'replica_driver.exe')
    if os.path.isfile(driver):
        return driver
    shutil.rmtree(tree, ignore_errors=True)
    os.makedirs(tree)
    archive = subprocess.run(['git', '-C', REPO, 'archive', ref], capture_output=True, check=True).stdout
    subprocess.run(['tar', '-x', '-C', tree], input=archive, check=True)
    shutil.copytree(os.path.join(REPO, 'third_party', 'webview2'), os.path.join(tree, 'third_party', 'webview2'))
    if not os.path.isfile(os.path.join(tree, 'tests', 'replica', 'replica_driver.cpp')):
        os.makedirs(os.path.join(tree, 'tests', 'replica'), exist_ok=True)
        shutil.copy(driver_source, os.path.join(tree, 'tests', 'replica'))
        with open(os.path.join(tree, 'CMakeLists.txt'), 'a', encoding='utf-8') as file:
            file.write('\nadd_executable(replica_driver tests/replica/replica_driver.cpp)\n'
                       'target_link_libraries(replica_driver PRIVATE launcher_logic)\n')
    subprocess.run(['cmake', '-G', 'Ninja', '-S', tree, '-B', os.path.join(tree, 'build'),
                    '-DCMAKE_BUILD_TYPE=Release'], check=True, capture_output=True)
    subprocess.run(['cmake', '--build', os.path.join(tree, 'build'), '--target', 'replica_driver'], check=True,
                   capture_output=True)
    return driver


def make_source(game, source, outside):
    """The replica: hard links to the game's files, then a player's own things beside and inside them."""
    linked = []
    for relative, full in release.game_files(game, []):  # every file of the layout, .bat ones included
        target = os.path.join(source, relative)
        os.makedirs(os.path.dirname(target), exist_ok=True)
        os.link(full, target)  # a second name for the game's file: nothing in the game folder changes
        linked.append(relative)
    foreign = {}

    def put(relative, data, protect=False):
        path = os.path.join(source, relative)
        write(path, data)
        if protect:
            read_only(path)
        foreign[relative] = path
        return path

    # the player's own files at the top, and non-Latin names
    put('play.bat', b'@start game\\binaries\\x64\\survarium.exe\r\n')
    put('notes.txt', b'my notes')
    put('screenshot.png', b'\x89PNG\r\n\x1a\n' + bytes(range(256)) * 40)
    put('Мои заметки.txt', 'заметки'.encode('utf-8'))
    put('Скриншоты/бой 1.png', b'\x89PNG cyrillic folder')
    put('日本語フォルダ/メモ.txt', 'メモ'.encode('utf-8'))
    # project trees, one with paths over 260 characters
    deep = '/'.join(['module_with_a_rather_long_descriptive_name_' + str(level) for level in range(6)])
    for name in ('Handler.cs', 'Handler.Designer.cs', 'Resources.resx'):
        put(f'projects/survarium-tools/src/{deep}/{name}', b'// generated\n' * 20)
    long_paths = [path for path in foreign.values() if len(path) >= 260]
    # just under 260 here, so a walk lists it; the same name in a game folder whose path is longer is not
    docs = os.path.join(source, 'projects', 'survarium-tools', 'docs')
    near_limit = put('projects/survarium-tools/docs/' + 'design_notes_'.ljust(250 - len(docs) - 4, 'x') + '.md',
                     b'# design notes')
    put('projects/survarium-tools/README.md', b'# tools', protect=True)
    put('projects/survarium-tools/settings.json', b'{"read only": true}', protect=True)
    for index in range(3):
        put(f'projects/map-editor/.git/objects/{index:02x}/{"ab" * 19}', b'x\x9c' + bytes([index]) * 64, protect=True)
    put('projects/map-editor/.git/HEAD', b'ref: refs/heads/main\n')
    put('projects/map-editor/.git/config', b'[core]\n')
    put('projects/map-editor/src/main.cpp', b'int main() {}\n')
    held = put('projects/map-editor/.vs/editor.db', b'SQLite format 3\x00' + bytes(4096))
    # another tool's unpacked output, as in the player's screenshot
    put('gameplay/drops.options', b'drops')
    put('player_input_stats/2025-11.csv', b'a,b\n1,2\n')
    # a large archive
    block = hashlib.sha256(b'replica').digest() * (1 << 15)  # 1 MB
    path = os.path.join(source, 'backup_2025.zip')
    with open(path, 'wb') as file:
        for _ in range(110):
            file.write(block)
    foreign['backup_2025.zip'] = path
    # foreign folders inside game\
    put('game/mods/better_textures/readme.txt', b'a mod')
    # DXVK beside survarium.exe as one player had it: its d3d11.dll without its dxgi.dll makes the game's
    # CreateSwapChain fail with E_NOINTERFACE; DXVK's log lands in the working folder
    for name in ('d3d11.dll', 'd3d10core.dll', 'survarium_d3d11.log', 'dxvk.conf'):
        put(f'game/binaries/x64/{name}', b'MZ DXVK stand-in: ' + name.encode())
    put('game/screenshots/shot_0001.png', b'\x89PNG shot')
    put('game/my save.txt', b'beside the archives')
    put('game/mods/old/deep.txt', b'deep inside game')
    # empty folders
    for relative in ('empty folder', 'projects/map-editor/build', 'game/empty_mod_folder'):
        os.makedirs(os.path.join(source, relative), exist_ok=True)
    # a junction and a symbolic link to a folder outside the source: never to be followed
    write(os.path.join(outside, 'sentinel.txt'), b'outside the source')
    os.makedirs(os.path.join(source, 'links'), exist_ok=True)
    junction = os.path.join(source, 'links', 'outside_junction')
    subprocess.run(['cmd', '/c', 'mklink', '/J', junction, outside], check=True, capture_output=True)
    made_symlink = True
    try:
        os.symlink(outside, os.path.join(source, 'links', 'outside_symlink'), target_is_directory=True)
        os.symlink(os.path.join(outside, 'sentinel.txt'), os.path.join(source, 'links', 'sentinel_symlink.txt'))
    except OSError as refusal:
        made_symlink = False
        print(f'     | symbolic links need Developer Mode or the privilege here: {refusal}')
    return linked, foreign, held, long_paths, near_limit, made_symlink


def remove_tree(folder, protected):
    """Our own test folder: links in it go as names (never followed); a read-only file of ours is cleared first, never
    one that is a game file's second name (`protected`: their (volume, file id)): its attributes are the game file's."""
    for top, folders, names in os.walk(folder, topdown=True):
        for name in list(folders):
            path = os.path.join(top, name)
            if os.path.islink(path) or os.path.isjunction(path):
                os.rmdir(path) if os.path.isjunction(path) or os.path.isdir(path) else os.unlink(path)
                folders.remove(name)
        for name in names:
            path = os.path.join(top, name)
            info = os.stat(path, follow_symlinks=False)
            if os.path.islink(path):
                os.unlink(path)
            elif info.st_file_attributes & stat.FILE_ATTRIBUTE_READONLY and (info.st_dev, info.st_ino) not in protected:
                os.chmod(path, stat.S_IWRITE)
    shutil.rmtree(folder)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--game', required=True, help='a Survarium folder (only read; its files get second names)')
    parser.add_argument('--build', required=True, help="this tree's build folder (replica_driver, the proxy)")
    parser.add_argument('--root', help='the test folder, on the game\'s drive (default <drive>\\resurvarium_replica_test)')
    args = parser.parse_args()
    game = os.path.abspath(args.game)
    root = os.path.abspath(args.root or os.path.join(os.path.splitdrive(game)[0] + os.sep, 'resurvarium_replica_test'))
    assert os.path.isfile(os.path.join(game, 'game', 'binaries', 'x64', 'survarium.exe')), f'no game in {game}'
    assert os.path.splitdrive(root)[0].lower() == os.path.splitdrive(game)[0].lower(), 'the root must be on the game\'s drive'
    for one, other in ((root, game), (game, root)):
        assert not os.path.normcase(one + os.sep).startswith(os.path.normcase(other + os.sep)), 'root and game overlap'
    game_files = [relative for relative, _ in release.game_files(game, [])]
    protected = set()
    for relative in game_files:
        info = os.stat(os.path.join(game, relative))
        protected.add((info.st_dev, info.st_ino))
    if os.path.exists(root):
        assert os.path.isfile(os.path.join(root, MARKER)), f'{root} exists and is not this test\'s: nothing done'
        remove_tree(root, protected)
    new_driver = os.path.join(os.path.abspath(args.build), 'replica_driver.exe')
    proxy = os.path.join(os.path.abspath(args.build), 'proxy', 'vostok_scaleform.dll')
    old_driver = build_old(os.path.abspath(args.build), os.path.join(HERE, 'replica_driver.cpp'))
    tags = subprocess.run(['git', '-C', REPO, 'tag', '--list', RELEASED], capture_output=True, text=True).stdout.split()
    released_driver = build_old(os.path.abspath(args.build), os.path.join(HERE, 'replica_driver.cpp'),
                                RELEASED if tags else RELEASED_COMMIT)

    game_before = listing(game, set(), hashed=False)
    links_before = {relative: os.stat(os.path.join(game, relative)).st_nlink for relative in game_files}
    source = os.path.join(root, 'Source')
    outside = os.path.join(root, 'Outside')
    upgraded = os.path.join(root, 'Upgraded', 'Survarium')
    fresh = os.path.join(root, 'Fresh', 'Survarium')
    released = os.path.join(root, 'Released130', 'Survarium')
    for folder in (upgraded, fresh, released):
        assert os.path.normcase(folder) != os.path.normcase(os.path.join(os.path.splitdrive(game)[0] + os.sep,
                                                                         'Resurvarium', 'Survarium'))
    try:
        write(os.path.join(root, MARKER), b'tests/replica/replica.py: removed at the end of every run\n')
        linked, foreign, held, long_paths, near_limit, made_symlink = make_source(game, source, outside)
        expected_game = {name for name, _, _ in release.read_known() if os.path.isfile(os.path.join(source, name))}
        sentinel = os.path.join(outside, 'sentinel.txt')
        print(f'== a. the source: {len(linked)} game files linked from {game}, {len(foreign)} foreign files '
              f'({len(long_paths)} with paths of 260 characters or more, the longest {max(map(len, long_paths))}), '
              f'symbolic links {"made" if made_symlink else "NOT made (no privilege)"}')
        expect(len(long_paths) >= 3, 'paths over 260 characters are in the source')
        before = listing(source, set(linked))
        outside_before = listing(outside, set())

        def unchanged(step):
            now = listing(source, set(linked))
            changed = sorted(path for path in set(before) | set(now) if before.get(path) != now.get(path))
            expect(not changed, f'{step}: the source is unchanged, {len(now)} entries ({changed[:5]})')
            expect(listing(outside, set()) == outside_before and os.stat(sentinel).st_nlink == 1,
                   f'{step}: the folder outside is unchanged and its file has no second name (nothing followed a link)')

        unchanged('after building it (listed twice)')

        print(f'== b. launcher {OLD_TAG} over it, twice (two starts), while another process holds a file open')
        with Holder(held):
            code, lines = run_driver(old_driver, 'update', source, upgraded, proxy, os.path.join(root, 'hashes_old.txt'))
        first_failure = next((line for line in lines if line.startswith(('failed', 'crashed'))), '')
        expect(code != 0 and first_failure, f'{OLD_TAG} fails: {first_failure[:300]}')
        parts = {path for path in files_in(upgraded) if path.endswith(LAUNCHER_OWN['PART'])}
        foreign_parts = {path for path in parts if path[:-len(LAUNCHER_OWN['PART'])] not in expected_game}
        record = recorded(upgraded)
        print(f'     | left: {len(files_in(upgraded))} files, {len(parts)} unfinished parts ({len(foreign_parts)} of '
              f'foreign files), the record names {len(record)} files ({len(record - expected_game)} not the game\'s)')
        expect(foreign_parts, f'{OLD_TAG} pulled foreign files in: {sorted(foreign_parts)[:4]}')
        unchanged(f'after {OLD_TAG}, first start')
        with Holder(held):
            code, lines = run_driver(old_driver, 'update', source, upgraded, proxy, os.path.join(root, 'hashes_old.txt'))
        again = next((line for line in lines if line.startswith(('failed', 'crashed'))), '')
        relinked = next((line for line in lines if line.startswith('links ')), '')
        expect(code != 0 and again == first_failure, f'{OLD_TAG} fails the same way at the next start: {again[:200]}')
        expect(relinked.split()[1:2] != ['0'], f'and rebuilt its folder first (removed and linked again): {relinked}')
        unchanged(f'after {OLD_TAG}, second start')

        print('== c. this tree over what it left, while the file is still held')
        with Holder(held):
            code, lines = run_driver(new_driver, 'update', source, upgraded, proxy, os.path.join(root, 'hashes_new.txt'))
        expect(code == 0, 'one run puts the folder right: ' + (lines[-1] if lines else ''))
        own = {LAUNCHER_OWN['ORIGINAL'], LAUNCHER_OWN['RECORD']}
        now = files_in(upgraded)
        expect(now == expected_game | own, f'the folder holds exactly the game\'s {len(expected_game)} files and the '
                                           f'launcher\'s own (extra {sorted(now - expected_game - own)[:5]}, missing '
                                           f'{sorted((expected_game | own) - now)[:5]})')
        expect(recorded(upgraded) == now - {LAUNCHER_OWN['RECORD']}, 'the record names exactly those files')
        expect(not empty_folders(upgraded), f'no folder is left empty: {empty_folders(upgraded)[:3]}')
        unchanged('after this tree\'s run over the stuck folder')
        code, lines = run_driver(new_driver, 'play', upgraded, proxy, os.path.join(root, 'runtime_upgraded.log'))
        expect(code == 0, 'the game starts from it: the runtime\'s self-test passes, runtime.cfg is written')
        expect(files_in(upgraded) == expected_game | own | {LAUNCHER_OWN['CONFIG']} and
               LAUNCHER_OWN['CONFIG'] in recorded(upgraded), 'runtime.cfg is in place and recorded, nothing else new')
        code, lines = run_driver(new_driver, 'update', source, upgraded, proxy, os.path.join(root, 'hashes_new.txt'))
        expect(code == 0 and not any(line.startswith('note') for line in lines) and
               'linked 0 copied 0 written 0 removed 0' in lines[-1] and LAUNCHER_OWN['CONFIG'] in recorded(upgraded),
               'the next check has nothing to do and keeps runtime.cfg (no loop)')
        unchanged('after the self-test and the next check')

        print('== d. this tree fresh over the same source (a new player)')
        with Holder(held):
            code, lines = run_driver(new_driver, 'update', source, fresh, proxy, os.path.join(root, 'hashes_fresh.txt'))
        expect(code == 0 and files_in(fresh) == expected_game | own and recorded(fresh) == expected_game | own -
               {LAUNCHER_OWN['RECORD']}, 'the same exact set from the start, recorded')
        code, lines = run_driver(new_driver, 'play', fresh, proxy, os.path.join(root, 'runtime_fresh.log'))
        expect(code == 0, 'the game starts from it (self-test)')
        unchanged('after the fresh setup')

        print('== e. the released 1.3.0 fresh over the same source, then this tree over its folder')
        dxvk = {f'game/binaries/x64/{name}' for name in ('d3d11.dll', 'd3d10core.dll', 'survarium_d3d11.log', 'dxvk.conf')}
        code, lines = run_driver(released_driver, 'update', source, released, proxy, os.path.join(root, 'hashes_130.txt'))
        expect(code == 0 and dxvk <= files_in(released),
               f'1.3.0 takes DXVK\'s files beside survarium.exe into its folder: {sorted(dxvk & files_in(released))}')
        code, lines = run_driver(new_driver, 'update', source, released, proxy, os.path.join(root, 'hashes_131.txt'))
        expect(code == 0 and files_in(released) == expected_game | own and not dxvk & files_in(released) and
               recorded(released) == expected_game | own - {LAUNCHER_OWN['RECORD']},
               'this tree takes them out of that folder (the source still has them): exactly the game\'s files are left')
        unchanged('after 1.3.0 and this tree over its folder')

        print('== f. uninstall')
        for folder in (upgraded, fresh, released):
            code, lines = run_driver(new_driver, 'uninstall', folder)
            expect(code == 0 and not os.path.exists(folder), f'{folder} is gone, nothing kept')
        unchanged('after both uninstalls')
        expect(listing(game, set(), hashed=False) == game_before, 'the game folder lists exactly as before')
    finally:
        print('== g. every test folder removed')
        if os.path.isfile(os.path.join(root, MARKER)):
            remove_tree(root, protected)
    expect(not os.path.exists(root), f'{root} is gone')
    links_after = {relative: os.stat(os.path.join(game, relative)).st_nlink for relative in game_files}
    expect(links_after == links_before, f'every game file\'s link count is back ({len(game_files)} files; '
                                        f'{sum(links_before.values())} names before, {sum(links_after.values())} after)')
    expect(listing(game, set(), hashed=False) == game_before, 'the game folder lists exactly as before the test')
    print(f'{len(failures)} failure(s)')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
