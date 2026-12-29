# 自动基础标定 WHEEL 修复记录（主机侧）

日期：2026-12-22

## 实板日志依据（用户提供）

- 2026-12-22T08:40:56Z：自动基础标定参数写入与 GET 回读成功；FL `RAW|0|200|500` 受理并 `COMPLETED`，但 `enc_fl/fr/rl/rr` 全为 0；UI 报 `AUTO_RAW_FL_NO_COUNT` 后停止，未执行 `CHECK`/`SAVE`。
- 用户确认新 iCar 通道修正后四轮物理轮动方向正确；手动动作必须把测试类型切为 `WHEEL` 才能实际带轮动。
- 判断：`RAW` 固定 `pulse=200` 很可能低于实际起动阈值；自动流程改用 WHEEL 闭环。

## 固件协议范围与故障阈值核对

- `firmware/src/motion/calibration.c`：`WHEEL` 参数为 `wheel 0..3`，`speed` 幅值 `50..max_speed_mm_s`（默认 `max_speed_mm_s=200`），`duration` `50..2000 ms`。
- `firmware/src/motion/motion_control.c` / `motion_control.h`：非零请求连续 `500 ms` 无计数锁存 `WHEEL_NO_COUNT` 并置测试 `FAULT`。
- 自动流程选择 `wheel index 0..3`、`speed=100 mm/s`、`duration=800 ms`：位于建议的 `500..1000 ms` 有界区间、符合固件合法范围，并超过 `500 ms` 阈值，使不转轮先报 `FAULT` 再被判定；独立 RAW 按钮保持 `pulse=200`、`duration=500 ms` 不变。

## 实际修改

- `tools/route_editor/app.py`：
  - 自动基础流程改为四轮 `CALIBRATE|WHEEL|0/1/2/3|100|800`，检查 `COMPLETED`、`fault=NONE` 与该轮 encoder 计数；失败错误码改为 `AUTO_WHEEL_*`，立即停止且不执行后续轮位/`CHECK`/`SAVE`/JSON。
  - 独立 FL/FR/RL/RR RAW 一键按钮保持原参数与原单测语义；自动按钮/说明/summary 文案改为 WHEEL/通用轮测结果。
  - UI 帮助补齐自动基础标定成功后步骤：地面摆正 `(0,0)` 与 +Y 朝向、绘制短直线、保存路线、保存并执行、保持 USB、查看并核对 SUMMARY/TRACE 判据；明确默认参数不等于物理精确标定，尺量距离/转角为可选精度校准项；保留 FR 车头大灯闪烁提示。
  - 诊断汇总同步 WHEEL 四轮状态/计数、后续步骤与安全提示。
- `tests/editor/test_auto_calibration_flow.py`：覆盖自动四轮 WHEEL 参数/顺序、协议范围与 500 ms 阈值、失败停止、成功 CHECK+SAVE+本地 JSON、UI 后续步骤帮助与诊断；`test_raw_wheel_buttons.py` 保持独立 RAW 断言通过。
- OpenSpec `06-build-python-route-editor` 的 `spec.md`/`design.md`/`tasks.md` 与 `tools/route_editor/README.md` 同步更新。

## 测试与校验结果

- 相关测试：`python -m unittest -v tests.editor.test_auto_calibration_flow tests.editor.test_raw_wheel_buttons` → 7 tests OK（日志：`auto_calibration_targeted.log`）。
- 完整 editor 测试：`python tests/editor/run_host_tests.py --evidence-dir evidence/host/editor` → 145 tests OK（1 个 POSIX 真实 C 管道测试在 Windows 跳过，退出码 0；证据：`result.json`/`unittest.log`）。
- OpenSpec：`openspec validate --all --strict` → 7 passed, 0 failed（日志：`openspec_validate_strict.log`）。

未执行烧录、COM 口或实板新动作；未修改 `exp_2`/`exp_3`；未提交或推送。
