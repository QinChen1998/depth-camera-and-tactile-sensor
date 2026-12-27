"""Exercise the real module payload with the non-elevated validation installer."""
import argparse
import configparser
import hashlib
import json
import os
import shutil
from pathlib import Path
import subprocess
import sys
import time

PROJECT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(PROJECT / 'tools'))
from run_offline_tests import test_environment

EXE = '触想工作台.exe'
RECORD = 'workbench-modules.ini'
MODULES = {1: 'depth_camera', 2: 'magnetic_tactile', 4: 'tactile_glove'}
SUITES = {1: ['rv-tuner-test', 'rv-assist-recovery-test', 'rv-usb-enrollment-test'],
          2: ['tactile-serial-test', 'tactile-visualization-test', 'tactile-3d-test', 'tactile-render-test'],
          4: ['glove-sdk-test']}


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b''):
            h.update(chunk)
    return h.hexdigest()


def selection(mask):
    return ','.join(name for bit, name in MODULES.items() if mask & bit)


def transitions(full):
    """Euler circuit on the directed graph, including all same-mask reinstalls."""
    edges = {i: list(range(1, full + 1)) for i in range(1, full + 1)}
    stack, route = [full], []
    while stack:
        if edges[stack[-1]]:
            stack.append(edges[stack[-1]].pop())
        else:
            route.append(stack.pop())
    require(len(set(zip(route, route[1:]))) == full * full, 'Incomplete transition coverage')
    return route


class Matrix:
    def __init__(self, build, with_suites):
        self.build = build
        self.receipt = json.loads((build / 'desktop-imaging.json').read_text(encoding='utf-8-sig'))
        self.edition = self.receipt['edition']
        self.full = {'Normal': 7, 'Customer': 3}[self.edition]
        self.variants = self.receipt['variants']
        source = build / 'test-setup' / 'validate-modules.exe'
        self.with_suites = with_suites
        self.logs = build / time.strftime('test-%Y%m%d-%H%M%S')
        self.logs.mkdir()
        self.temp = self.logs / 'tmp'
        self.temp.mkdir()
        self.events = []
        self.summary = dict(edition=self.edition, scope='validation installer, offline, isolated',
                            suites=with_suites, passed=False, events=self.events)
        require(source.resolve() == source and source.is_file(), 'Missing validation setup')
        self.base = self.logs / 'setup'
        self.base.mkdir()
        self.setup = self.base / source.name
        shutil.copyfile(source, self.setup)
        expected = source.with_suffix('.exe.sha256').read_text(encoding='utf-8-sig').split()[0]
        require(digest(self.setup) == expected, 'Invalid test installer checksum')
        self.summary['setup_sha256'] = expected
        print(self.edition, self.logs, flush=True)

    def record(self, **event):
        self.events.append(event)
        print(json.dumps(event, ensure_ascii=False), flush=True)
        self.save()

    def save(self):
        (self.logs / 'summary.json').write_text(json.dumps(self.summary, indent=2, ensure_ascii=False),
                                                encoding='utf-8')

    def install(self, app, action, *args, error=False):
        log = self.logs / (action + '.log')
        cmd = [str(self.setup), '/SP-', '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART',
               '/DIR=' + str(app), '/LOG=' + str(log), *args]
        proc = subprocess.run(cmd, cwd=self.base, timeout=240, creationflags=subprocess.CREATE_NO_WINDOW)
        require(bool(proc.returncode) == error, f'{action} unexpected exit {proc.returncode}, see {log}')
        if not error:
            text = log.read_text(encoding='utf-8-sig', errors='replace')
            require('Selected modules:' in text and 'Exception message:' not in text, f'Unexpected setup log: {log}')
        return proc.returncode

    def verify(self, app, mask, tag, sentinel=False):
        expected = self.variants[str(mask)]
        observed = {p.relative_to(app).as_posix(): digest(p) for p in app.rglob('*')
                    if p.is_file() and p.name not in ('unins000.exe', 'unins000.dat')}
        if sentinel:
            require(observed.pop('my-notes.txt', '') == hashlib.sha256(b'keep').hexdigest(),
                    'User file changed or disappeared')
        diff = [p for p in set(observed) | set(expected['files']) if observed.get(p) != expected['files'].get(p)]
        require(not diff, f'{tag} wrong files or hashes: {diff}')
        require((app / 'unins000.exe').is_file() and (app / 'unins000.dat').is_file(), 'Missing uninstaller')
        require(not (app / '.dcts-rollback').exists(), 'Backup left after update')
        record = configparser.ConfigParser(interpolation=None)
        record.optionxform = str
        record.read(app / RECORD, encoding='utf-16')
        require(record['installation']['edition'] == self.edition and
                record['installation']['components'] == selection(mask) and
                record['installation']['mask'] == str(mask) and record['installation']['schema'] == '1' and
                record['installation']['version'] == self.receipt['installer_version'], 'Bad selection receipt')
        observed.pop(RECORD)
        require(dict(record['files']) == observed, 'Bad installed file inventory')
        env = test_environment(None, self.temp, app)
        out = self.logs / (tag + '.json')
        subprocess.run([str(app / EXE), '--edition-info', str(out)], cwd=app, env=env, timeout=30, check=True)
        info = json.loads(out.read_text(encoding='utf-8-sig'))
        require(info == {k: v for k, v in expected.items() if k != 'files'}, 'Installed edition info mismatch')

    def exercise(self, app, mask):
        env = test_environment(None, self.temp, app)
        unavailable = []
        if not mask & 1:
            unavailable.append('rv-tuner-test')
        if not mask & 1 or self.edition == 'Customer':
            unavailable.append('motion-offline')
        if not mask & 2:
            unavailable.append('tactile-serial-test')
        if not mask & 4:
            unavailable += ['glove-only', 'glove-offline', 'glove-sdk-test']
        if mask != self.full:
            unavailable.append('port-ui-smoke-test')
        for flag in unavailable:
            proc = subprocess.run([str(app / EXE), '--' + flag], cwd=app, env=env, timeout=15)
            require(proc.returncode == 3, f'Unexpected response to --{flag} in {mask}')
        flags = ['workspace-modules-test']
        if self.with_suites:
            for bit in SUITES:
                if mask & bit:
                    flags += SUITES[bit]
            if mask == self.full:
                flags.append('port-ui-smoke-test')
        out = self.logs / f'suites-{mask}'
        cmd = [sys.executable, '-X', 'utf8', '-B', str(PROJECT / 'tools/run_offline_tests.py'),
               '--configuration', 'Release', '--executable', str(app / EXE), '--qt-root', str(app),
               '--local-runtime', '--output', str(out), '--flags', *flags]
        run = subprocess.run(cmd, cwd=PROJECT, timeout=1800)
        results = json.loads((out / 'summary.json').read_text(encoding='utf-8'))
        require(run.returncode == 0 and results['passed'], f'Offline suites failed in {out}')
        self.record(action='fresh', mask=mask, rejected=unavailable,
                    checks={item['flag']: item['checks'] for item in results['results']})

    def uninstall(self, app, sentinel=False):
        require((app / 'unins000.exe').is_file(), f'Missing uninstaller: {app}')
        log = self.logs / (app.name + '-uninstall.log')
        proc = subprocess.run([str(app / 'unins000.exe'), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART',
                               '/LOG=' + str(log)], cwd=self.base, timeout=180, creationflags=subprocess.CREATE_NO_WINDOW)
        require(proc.returncode == 0, f'Uninstall failed: {log}')
        for _ in range(100):
            remaining = sorted(p.relative_to(app).as_posix() for p in app.rglob('*') if p.is_file())
            if remaining == (['my-notes.txt'] if sentinel else []):
                break
            time.sleep(.1)
        else:
            raise RuntimeError(f'Leftovers on uninstall: {remaining}')
        if sentinel:
            require((app / 'my-notes.txt').read_bytes() == b'keep', 'Uninstall changed user data')
        self.record(action='uninstall', target=app.name, preserved_user_file=sentinel)

    def bad_arguments(self):
        app = self.base / 'case-9'
        cases = [('/COMPONENTS=',), ('/COMPONENTS=core',), ('/COMPONENTS=unknown',),
                 ('/COMPONENTS=depth_camera,unknown',), ('/COMPONENTS=depth_camera,depth_camera',),
                 ('/TYPE=full', '/COMPONENTS=magnetic_tactile'), ('/COMPONENTS=depth_camera,',),
                 ('/TYPE=not-supported',), ('/COMPONENTS=depth_camera', '/COMPONENTS=magnetic_tactile'),
                 ('/TYPE=custom', '/COMPONENTS=!depth_camera')]
        if self.edition == 'Customer':
            cases += [('/COMPONENTS=tactile_glove',), ('/COMPONENTS=depth_camera,tactile_glove',)]
        for i, args in enumerate(cases):
            self.install(app, f'invalid-{i}', *args, error=True)
            require(not app.exists(), 'Invalid command created a deployment')
        self.record(action='invalid-arguments', rejected=len(cases))

    def switch(self):
        app = self.base / 'case-0'
        self.install(app, 'initial')
        (app / 'my-notes.txt').write_bytes(b'keep')
        try:
            self.verify(app, self.full, 'initial', True)
            route = transitions(self.full)
            for before, after in zip(route, route[1:]):
                tag = f'switch-{before}-{after}'
                arg = '/TYPE=full' if after == self.full else '/COMPONENTS=' + selection(after)
                self.install(app, tag, arg)
                self.verify(app, after, tag, True)
                self.record(action='switch', previous=before, selected=after)
            self.install(app, 'reduce', '/COMPONENTS=magnetic_tactile')
            self.verify(app, 2, 'reduce', True)
            self.install(app, 'keep')
            self.verify(app, 2, 'keep', True)
            self.record(action='remember-selection')
            # Remove a single test-installed file to exercise a repair. These
            # tests never target an interactive or registered installation.
            (app / 'CxwlTactile.dll').unlink()
            self.install(app, 'repair')
            self.verify(app, 2, 'repair', True)
            self.record(action='repair')
            blocked = app / '.dcts-rollback'
            blocked.mkdir()
            self.install(app, 'existing-backup', '/TYPE=full', error=True)
            require(blocked.is_dir(), 'Removed an existing rollback folder')
            blocked.rmdir()
            unknown = app / 'CxwlDepthSdk.dll'
            unknown.write_bytes(b'unmanaged')
            try:
                self.install(app, 'unmanaged', '/TYPE=full', error=True)
                require(unknown.read_bytes() == b'unmanaged', 'Overwrote a file not owned by the installer')
            finally:
                unknown.unlink()
            self.verify(app, 2, 'blocked', True)
            self.record(action='preexisting-backup-and-unmanaged-file-protected')
            with (app / EXE).open('rb'):
                locked = self.install(app, 'locked', '/TYPE=full', error=True)
            self.verify(app, 2, 'locked', True)
            self.record(action='locked', code=locked)
            failed = self.install(app, 'rollback', '/TYPE=full', '/FailAfterCopy=1', error=True)
            require(failed == 5, 'Expected an actual Inno file copy failure')
            self.verify(app, 2, 'rollback', True)
            self.record(action='rollback', code=failed)
            notice = app / 'cxwl-tactile-sdk' / 'Third-Party-Notices.txt'
            original = notice.read_bytes()
            try:
                notice.write_bytes(b'user modified')
                conflict = self.install(app, 'conflict', '/COMPONENTS=depth_camera', error=True)
                require(notice.read_bytes() == b'user modified', 'Modified dependency was removed')
            finally:
                notice.write_bytes(original)
            self.verify(app, 2, 'conflict', True)
            self.record(action='modified-file', code=conflict)
            self.install(app, 'restore-full', '/TYPE=full')
            self.verify(app, self.full, 'restore-full', True)
            self.record(action='restore-full')
        finally:
            self.uninstall(app, True)

    def run(self):
        for i in range(10):
            target = self.base / f'case-{i}'
            require(not target.exists() and target.resolve() == target, f'Existing validation path: {target}')
        (self.base / 'validation-only.flag').write_text('Offline module validation\n', encoding='utf-8')
        try:
            self.bad_arguments()
            self.switch()
            for mask in range(1, self.full + 1):
                app = self.base / f'case-{mask}'
                try:
                    self.install(app, f'fresh-{mask}', '/TYPE=custom', '/COMPONENTS=' + selection(mask))
                    self.verify(app, mask, f'fresh-{mask}')
                    self.exercise(app, mask)
                finally:
                    if (app / 'unins000.exe').is_file():
                        self.uninstall(app)
            self.summary['passed'] = True
        except Exception as error:
            self.summary['error'] = str(error)
            raise
        finally:
            self.save()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build_directory', type=Path, help='Fresh build with -WithValidationInstaller')
    parser.add_argument('--with-suites', action='store_true', help='Also run every applicable offline suite')
    options = parser.parse_args()
    directory = options.build_directory.resolve()
    require(os.name == 'nt' and (PROJECT / 'x64/validation').resolve() in directory.parents,
            'Use an isolated x64/validation build on Windows')
    Matrix(directory, options.with_suites).run()
