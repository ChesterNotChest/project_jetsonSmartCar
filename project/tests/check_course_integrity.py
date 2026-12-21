"""Record/verify current coursework files, including existing local edits."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
BASELINE = ROOT / 'evidence/build/course_source_baseline.json'


def snapshot():
    output = subprocess.check_output(
        ['git', 'ls-files', '-z', '--cached', '--others', '--exclude-standard', '--', 'exp_2', 'exp_3'],
        cwd=ROOT.parent)
    return {name: hashlib.sha256((ROOT.parent / name).read_bytes()).hexdigest()
            for name in sorted(set(output.decode('utf-8').strip('\0').split('\0')))
            if name and (ROOT.parent / name).is_file()}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('mode', choices=['record', 'verify'])
    args = parser.parse_args()
    current = snapshot()
    if args.mode == 'record':
        BASELINE.parent.mkdir(parents=True, exist_ok=True)
        BASELINE.write_text(json.dumps({'timestamp_utc': datetime.now(timezone.utc).isoformat(),
                                       'files': current}, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
        print(f'RECORDED {len(current)} coursework files with current local edits')
    else:
        before = json.loads(BASELINE.read_text(encoding='utf-8'))['files']
        changed = sorted(name for name in before.keys() | current.keys() if before.get(name) != current.get(name))
        result = {'timestamp_utc': datetime.now(timezone.utc).isoformat(),
                  'files_checked': len(current), 'changed': changed, 'pass': not changed}
        (BASELINE.parent / 'course_integrity.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
        if changed:
            raise SystemExit('Coursework changed during verification: ' + ', '.join(changed))
        print(f'PASS {len(current)} coursework files unchanged')


if __name__ == '__main__':
    main()
