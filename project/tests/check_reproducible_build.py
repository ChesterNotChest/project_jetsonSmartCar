"""Rebuild the prepared isolated product from clean outputs and compare hashes."""
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import shutil
import subprocess

PROJECT = Path(__file__).resolve().parents[1]


def main():
    root = Path(os.environ.get('ROOT', str(Path.home() / 'ohos-route-car'))).resolve()
    out = (root / 'out/slhsp104/route_car').resolve()
    if not out.is_relative_to(root) or not (root / '.route_car_prepare.json').is_file():
        raise SystemExit('A prepared isolated route_car workspace is required')
    if not (out / 'build.ninja').is_file():
        raise SystemExit('Build route_car before the clean reproduction check')
    ninja = root / 'prebuilts/build-tools/linux-x86/bin/ninja'
    if not ninja.is_file():
        ninja = Path(shutil.which('ninja') or '/missing-ninja')
    dist = PROJECT / 'dist/firmware'
    first = json.loads((dist / 'manifest.json').read_text())
    print('CLEAN isolated route_car outputs', flush=True)
    subprocess.run([str(ninja), '-C', str(out), '-t', 'clean'], check=True)
    env = dict(os.environ, ROOT=str(root))
    subprocess.run(['bash', str(PROJECT / 'firmware/scripts/build_route_car.sh')], env=env, check=True)
    second = json.loads((dist / 'manifest.json').read_text())
    comparisons = {name: {'before': info['sha256'],
                          'after': second['artifacts'][name]['sha256'],
                          'equal': info['sha256'] == second['artifacts'][name]['sha256']}
                   for name, info in first['artifacts'].items()}
    same_input = first['input']['input_tree_sha256'] == second['input']['input_tree_sha256']
    same_tools = all(first['tools'][name]['version'] == second['tools'][name]['version']
                     for name in ('python', 'arm_gcc'))
    passed = same_input and same_tools and all(item['equal'] for item in comparisons.values())
    report = {'timestamp_utc': datetime.now(timezone.utc).isoformat(),
              'input_equal': same_input, 'tool_versions_equal': same_tools,
              'input_tree_sha256': second['input']['input_tree_sha256'],
              'clean_output_directory': str(out), 'artifacts': comparisons, 'pass': passed}
    (PROJECT / 'evidence/build/reproducibility.json').write_text(json.dumps(report, indent=2) + '\n')
    print(f"{'PASS' if passed else 'FAIL'} clean reproduction", flush=True)
    raise SystemExit(0 if passed else 1)


if __name__ == '__main__':
    main()
