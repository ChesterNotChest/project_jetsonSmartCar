"""Verify current delivery artifacts and join software evidence into an index."""
from __future__ import annotations

from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read(relative):
    return json.loads((ROOT / relative).read_text(encoding='utf-8'))


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    host = read('evidence/host/integrated/result.json')
    editor = read('evidence/host/editor/result.json')
    if not host['passed'] or editor['exit_code'] != 0:
        raise SystemExit('Software gates must pass before delivery')
    build_checks = ['evidence/build/stack_usage.json', 'evidence/build/reproducibility.json',
                    'evidence/build/course_integrity.json', 'evidence/build/ram_overflow/result.json']
    for path in build_checks:
        if not read(path)['pass']:
            raise SystemExit(f'Delivery check failed: {path}')
    for name, expected in host['source_sha256'].items():
        if digest(ROOT / name) != expected:
            raise SystemExit(f'Source changed since host verification: {name}')
    builds = []
    for variant, directory in [('release', 'dist/firmware'), ('diagnostic', 'dist/diagnostic')]:
        manifest = read(f'{directory}/manifest.json')
        if not manifest['foundation_check']['pass'] or manifest['build']['exit_code'] != 0:
            raise SystemExit(f'Build checks failed: {variant}')
        for name, info in manifest['artifacts'].items():
            artifact = ROOT / directory / name
            if artifact.stat().st_size != info['size'] or digest(artifact) != info['sha256']:
                raise SystemExit(f'Artifact mismatch: {artifact}')
        if variant == 'release' and manifest['test_hooks']:
            raise SystemExit('Release contains diagnostic hooks')
        if variant == 'diagnostic' and not manifest['test_hooks']:
            raise SystemExit('Diagnostic hooks are missing')
        builds.append({'variant': variant, 'manifest': f'{directory}/manifest.json',
                       'manifest_sha256': digest(ROOT / directory / 'manifest.json'),
                       'bin_sha256': manifest['artifacts']['route_car.bin']['sha256'],
                       'build_id': manifest['build_id']})
    index = {'schema_version': 1, 'timestamp_utc': datetime.now(timezone.utc).isoformat(),
             'software_status': 'passed', 'builds': builds,
             'host_gates': host['gates'],
             'build_checks': build_checks,
             'windows_ui': {'result': 'evidence/host/editor/result.json', **editor},
             'hardware_status': 'awaiting_user_validation', 'hardware_runs': [],
             'review': ['evidence/contract-review.md', 'evidence/review/final-code-review.md',
                        'evidence/review/resolution.md'],
             'acceptance': 'evidence/acceptance-summary.md'}
    (ROOT / 'evidence/index.json').write_text(json.dumps(index, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    release = builds[0]
    lines = ['# 软件交付验收摘要', '',
             '路线控制、标定持久化、采样、串口协议与 Windows 窗口已完成软件验证。', '',
             f"- WSL 核心验证：{len(host['gates'])} 类全部通过。",
             f"- Windows UI：{editor['tests_run']} 项，退出码 {editor['exit_code']}。",
             '- 真实 C 进程与 Python 控制器的首次连接、Flash 恢复、执行和分页结果回读已纳入核心验证。',
             '- 诊断镜像与发布镜像分别经过 ARM 构建和 ELF 校验。',
             f"- 发布 BIN SHA-256：`{release['bin_sha256']}`。", '',
             '## 使用入口', '',
             '烧录 `dist/firmware/route_car.bin`，切回 GND 并复位，释放监视器/烧录软件的串口连接，双击 `start_ui.cmd`。首次使用在窗口完成轮位、方向、距离及转角标定，CHECK 后显式 SAVE；后续上电自动加载。', '',
             '## 实板记录', '',
             '集中烧录、四轮物理映射、距离/角度精度、USB 线路行为和传感器时序由首次实板验收填写。记录入口为 `docs/acceptance.md` 与 `evidence/hardware/`，对应 OpenSpec 实板任务保持待验收。', '',
             '软件命令、日志哈希、固件清单与审查入口见 `evidence/index.json`。', '']
    (ROOT / 'evidence/acceptance-summary.md').write_text('\n'.join(lines), encoding='utf-8')
    print('PASS delivery artifacts, source hashes and evidence index')


if __name__ == '__main__':
    main()
