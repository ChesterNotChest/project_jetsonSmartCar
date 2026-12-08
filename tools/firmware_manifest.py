"""Write or check portable manifests for the canonical firmware directories."""

import argparse
import hashlib
import json
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
SUFFIXES = {'.bin', '.elf', '.hex', '.map'}


def inventory(directory):
    entries = []
    for path in sorted(directory.rglob('*')):
        if path.is_file() and path.suffix.lower() in SUFFIXES:
            entries.append({
                'file': path.relative_to(directory).as_posix(),
                'bytes': path.stat().st_size,
                'sha256': hashlib.sha256(path.read_bytes()).hexdigest(),
            })
    return {'schema_version': 1, 'artifacts': entries}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--write', action='store_true')
    mode.add_argument('--check', action='store_true')
    args = parser.parse_args()
    directories = sorted([*ROOT.glob('exp_2/task*/firmware'),
                          *ROOT.glob('exp_3/task*/firmware')])
    failures = []
    count = 0
    for directory in directories:
        current = inventory(directory)
        manifest = directory / 'manifest.json'
        sums = directory / 'SHA256SUMS'
        expected_sums = ''.join(f"{entry['sha256']}  {entry['file']}\n"
                                for entry in current['artifacts'])
        if args.write:
            manifest.write_text(json.dumps(current, indent=2) + '\n', encoding='utf-8')
            sums.write_text(expected_sums, encoding='ascii')
        else:
            try:
                recorded = json.loads(manifest.read_text(encoding='utf-8'))
                if current != recorded:
                    failures.append(f'{manifest.relative_to(ROOT)}: artifact list/hash mismatch')
                if sums.read_text(encoding='ascii') != expected_sums:
                    failures.append(f'{sums.relative_to(ROOT)}: checksum list mismatch')
            except (OSError, ValueError) as error:
                failures.append(f'{directory.relative_to(ROOT)}: {error}')
        count += len(current['artifacts'])
        print(f"{directory.relative_to(ROOT).as_posix()}: {len(current['artifacts'])} artifacts")
    for failure in failures:
        print('FAIL:', failure)
    print(f"{'FAIL' if failures else 'OK'}: {count} artifacts in {len(directories)} directories")
    return 1 if failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
