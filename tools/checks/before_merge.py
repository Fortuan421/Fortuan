#!/usr/bin/env python3
"""Every quick check at once, before a merge:  python3 tools/checks/before_merge.py

GitHub's builders do not start (account locked since 1 Jan 2027) and a full build takes an hour, so this is what stands
between a mistake and main. It needs Python alone and is done in seconds. Exit 1 when a check fails."""
import glob, os, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
CHECKS = [
    'tools/checks/check_windows_names.py', 'tools/checks/check_files.py', 'tools/bugs/check_threads.py',
    'tools/native-app/check_notes.py', 'tools/native-app/check_icon.py', 'tools/native-app/check_clear.py',
    'tools/native-app/check_colours.py', 'tools/native-app/check_glow.py', 'tools/native-app/check_capitals.py',
    'tools/checks/check_dial_tips.py', 'tools/checks/check_commit_messages.py',
    'tools/checks/check_better.py', 'tools/checks/check_ci_needs.py',
]
TESTS = ['tools/checks/test_*.py', 'tools/release-watch/test_*.py', 'tools/native-app/test_*.py']


def run(path):
    start = time.time()
    try:
        r = subprocess.run([sys.executable, os.path.join(ROOT, path)], cwd=ROOT, capture_output=True, text=True, timeout=120)
        code, said = r.returncode, (r.stdout + r.stderr).strip()
    except subprocess.TimeoutExpired:
        code, said = 1, 'not done after 2 minutes'
    return path, code, said, time.time() - start


def main():
    todo = CHECKS + sorted(os.path.relpath(p, ROOT) for t in TESTS for p in glob.glob(os.path.join(ROOT, t)))
    with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        done = list(pool.map(run, todo))
    bad = [d for d in done if d[1]]
    for path, _, said, _ in bad:
        print(f'FAILED {path}\n' + '\n'.join('  ' + line for line in said.split('\n')[-25:]))
    print(f'{len(done) - len(bad)} of {len(done)} quick checks passed')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
