"""End-to-end launcher checks with a synthetic ISO and a fake engine.

No game data is used. Works against the native build or the Windows build:
  python3 tests/test_flow.py build/NarutoLauncherCli --fake-engine build/fake_engine --platform linux-x64
  python  tests\\test_flow.py build\\NarutoLauncherCli.exe --fake-engine build\\fake_engine.exe --platform windows-x64
A wrapper script (for example one that calls Wine) can be given as the launcher.
"""
from pathlib import Path
import argparse, hashlib, json, os, re, shutil, struct, subprocess, tempfile

p = argparse.ArgumentParser()
p.add_argument('launcher', type=Path)
p.add_argument('--fake-engine', type=Path, required=True)
p.add_argument('--platform', required=True, help='windows-x64, linux-x64, ...')
p.add_argument('--slow', action='store_true', help='also run the 60 s smoke-test timeout case')
a = p.parse_args()
launcher = a.launcher.resolve()
engine_suffix = a.fake_engine.suffix  # ".exe" on Windows


def local_path(path):
    """Map a path printed by a Windows build (possibly under Wine) to this OS."""
    if os.name != 'nt' and re.match(r'^[A-Za-z]:\\', path):
        return Path(subprocess.check_output(['winepath', '-u', path], text=True,
                                            env=dict(os.environ, WINEDEBUG='-all')).strip())
    return Path(path)


def record(name, sector, size, directory=False):
    n = 33 + len(name) + (0 if len(name) % 2 else 1)
    b = bytearray(n); b[0] = n
    struct.pack_into('<I', b, 2, sector); struct.pack_into('>I', b, 6, sector)
    struct.pack_into('<I', b, 10, size); struct.pack_into('>I', b, 14, size)
    b[25] = 2 if directory else 0; b[28:32] = b'\x01\x00\x00\x01'; b[32] = len(name); b[33:33 + len(name)] = name
    return bytes(b)


def image(serial='SLES_556.05'):
    data = bytearray(24 * 2048); pvd = memoryview(data)[16 * 2048:17 * 2048]
    pvd[:7] = b'\x01CD001\x01'; pvd[40:72] = b'SYNTHETIC TEST'.ljust(32, b' ')
    struct.pack_into('<I', pvd, 80, 24); struct.pack_into('>I', pvd, 84, 24)
    root = record(b'\0', 20, 2048, True); pvd[156:156 + len(root)] = root
    config = f'BOOT2 = cdrom0:\\{serial};1\r\nVER = 1.00\r\nVMODE = PAL\r\n'.encode()
    data[21 * 2048:21 * 2048 + len(config)] = config
    elf = bytearray(64); elf[:6] = b'\x7fELF\x01\x01'; elf[18] = 8; elf[20] = 1; elf[40:48] = b'SYNTHELF'
    data[22 * 2048:22 * 2048 + 64] = elf
    entries = root + record(b'\1', 20, 2048, True) + record(b'SYSTEM.CNF;1', 21, len(config)) + \
        record((serial + ';1').encode(), 22, 64)
    data[20 * 2048:20 * 2048 + len(entries)] = entries
    return bytes(data), bytes(elf)


sha = lambda b: hashlib.sha256(b).hexdigest()
cases = []
with tempfile.TemporaryDirectory(prefix='nnl-flow-') as tmp:
    d = Path(tmp)
    iso_bytes, elf_bytes = image()
    iso = d / 'Naruto (Europe) teste ção.iso'  # spaces and non-ASCII on purpose
    iso.write_bytes(iso_bytes)
    resources = d / 'Resources'
    engine = resources / 'Engines/europe-sles-55605' / ('ps2run' + engine_suffix)
    engine.parent.mkdir(parents=True)
    shutil.copy2(a.fake_engine, engine)
    library = engine.parent / 'SDL2.dll'
    library.write_bytes(b'fake library for hashing only')

    def catalog(**override):
        profile = dict(id='europe-sles-55605', title='Ultimate Ninja 5 — Europa', scope='original-european',
                       isoSHA256=sha(iso_bytes), elfSHA256=sha(elf_bytes),
                       engine='Engines/europe-sles-55605/ps2run' + engine_suffix, engineSHA256=sha(engine.read_bytes()),
                       libraries={'Engines/europe-sles-55605/SDL2.dll': sha(library.read_bytes())}, videoMode='pal',
                       platform=a.platform, minimumMacOS='26.0', hotKernels=True, frameCounter='617afc,194')
        profile.update(override)
        profile = {k: v for k, v in profile.items() if v is not None}
        (resources / 'engines.json').write_text(json.dumps(dict(schema=1, profiles=[profile])), encoding='utf-8')

    env = dict(os.environ, NNL_TEST_SECRET='must-not-reach-the-game', WINEDEBUG='-all')
    if os.name != 'nt' and not a.platform.startswith('windows'):
        env['HOME'] = str(d / 'home'); (d / 'home').mkdir(); env.pop('XDG_DATA_HOME', None)

    def run(*args, timeout=120):
        return subprocess.run([str(launcher), '--resources', str(resources), *args], capture_output=True,
                              timeout=timeout, env=env, encoding='utf-8', errors='replace')

    catalog()
    r = run('--inspect', str(iso)); assert r.returncode == 0, r.stderr
    j = json.loads(r.stdout)
    assert j['matchedProfile'] == 'europe-sles-55605' and j['originalEuropeanValidated'], j
    assert j['inspection']['volume'] == 'SYNTHETIC TEST' and j['inspection']['videoMode'] == 'PAL'
    assert j['inspection']['elfEntry'] == dict(path='SLES_556.05', sector=22, size=64)
    assert 'teste ção' in j['inspection']['path']
    cases.append('inspect-matches-profile-unicode-path')

    r = run('--plan', str(iso)); assert r.returncode == 0, r.stderr
    plan = json.loads(r.stdout)
    assert plan['profile'] == 'europe-sles-55605'
    assert plan['arguments'][1:3] == ['--disc', j['inspection']['path']] and '--pal' in plan['arguments']
    assert plan['environment']['PS2_PACING'] == 'original' and plan['environment']['PS2_SCALE'] == '1'
    assert plan['environment']['PS2_VU_HOT_COMPILED'] == '1' and plan['environment']['PS2_TEST_MUTE'] == '1'
    assert plan['environment']['PS2_GAME_FRAME_COUNTER'] == '617afc,194'
    assert 'NNL_TEST_SECRET' not in plan['environment']
    extracted = local_path(plan['arguments'][0])
    assert extracted.read_bytes() == elf_bytes, 'ELF extracted with the wrong content'
    cases += ['plan-arguments-and-environment', 'secret-environment-not-forwarded', 'elf-extracted-and-verified']
    r2 = run('--plan', str(iso)); assert r2.returncode == 0 and json.loads(r2.stdout)['arguments'] == plan['arguments']
    cases.append('plan-is-stable-and-reuses-save-folder')

    r = run('--smoke-test', str(iso)); assert r.returncode == 0, (r.stdout, r.stderr)
    result = json.loads(r.stdout)
    assert result['complete'] and not result['timedOut'] and result['exitCode'] == 0, result
    log = local_path(result['log']).read_text(encoding='utf-8', errors='replace')
    assert 'leaked=no' in log and 'hidden=yes' in log and 'arg[10]=--frames' in log, log
    cases.append('smoke-test-runs-engine-with-private-log')

    r = run('--plan', str(iso), '--video-mode', 'ntsc')
    assert r.returncode != 0 and 'apenas a cadência PAL' in r.stderr; cases.append('ntsc-rejected')

    original = engine.read_bytes()
    engine.write_bytes(original + b'tampered')
    r = run('--plan', str(iso)); assert r.returncode != 0 and 'motor do jogo foi alterado' in r.stderr, r.stderr
    engine.write_bytes(original); cases.append('tampered-engine-blocked')

    library.write_bytes(b'tampered library')
    r = run('--plan', str(iso)); assert r.returncode != 0 and 'biblioteca do motor foi alterada' in r.stderr
    library.write_bytes(b'fake library for hashing only'); cases.append('tampered-library-blocked')

    catalog(engine='../outside' + engine_suffix)
    r = run('--plan', str(iso)); assert r.returncode != 0 and 'Caminho inválido' in r.stderr, r.stderr
    cases.append('engine-path-escape-blocked')

    catalog(platform=None)
    r = run('--plan', str(iso)); assert r.returncode != 0 and 'macos-arm64' in r.stderr, r.stderr
    cases.append('macos-engine-refused-on-other-platform')

    catalog(frameCounter='617afc;rm -rf')
    r = run('--plan', str(iso)); assert r.returncode != 0 and 'Contador de desempenho' in r.stderr
    cases.append('invalid-frame-counter-blocked')

    catalog(scope='modded')
    r = run('--plan', str(iso)); assert r.returncode != 0 and 'europeia PAL' in r.stderr; cases.append('wrong-scope-blocked')

    catalog()
    tampered_iso = bytearray(iso_bytes); tampered_iso[23 * 2048] = 1
    iso.write_bytes(tampered_iso)
    r = run('--plan', str(iso)); assert r.returncode != 0 and 'precisa de adaptação' in r.stderr
    iso.write_bytes(iso_bytes); cases.append('modified-iso-same-serial-blocked')

    if a.slow:
        (engine.parent / 'hang').write_text('1')
        r = run('--smoke-test', str(iso), timeout=180)
        result = json.loads(r.stdout)
        assert r.returncode == 1 and result['timedOut'] and not result['complete'], result
        cases.append('smoke-test-timeout-terminates-engine')

print(json.dumps(dict(passed=len(cases), cases=cases), indent=2, ensure_ascii=False))
