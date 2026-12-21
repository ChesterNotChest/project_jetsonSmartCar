# Proposal

## Why

现有固件通过 USART1 打印日志，接收器处于关闭状态。绘图路线需要完整上传、受理确认、默认 USB 保持连接下的执行与结果回读，并支持可选脱线运行；标定需要经 USB 的 `CALIBRATE` 动作保存到 Flash、启动自动加载与诊断，因此建立可校验、可重试的双向命令服务。

## What Changes

- 开启 PA10 RX，加入有界收发、分帧与 CRC、错误恢复和响应关联。
- 实现暂存路线 BEGIN/POINT/COMMIT，完整校验后原子提交。
- 管理上电会话、请求去重、EXECUTE 受理及 MCU 2 秒倒计时，提供 STOP 和状态回读；默认 USB 保持连接完成流程，倒计时/运行期间拔出 USB 为可选验收路径，重连读取同会话结果。
- 暴露标定命令与结果分页接口，转发 `CALIBRATE` 的 `SAVE`、`LOAD`、`DEFAULTS`、`DIAG` 动作并按 `docs/contracts.md` 扩展节返回持久化与诊断字段，便于 02、04、05、06 接入。
- 复位后会话与路线/结果清空，标定由启动自动加载 Flash 有效记录恢复；窗口以零 session STATUS 识别复位后直接显示自动加载的 `calibrated` 状态，减少重复上传。
- 依赖 `01-establish-controller-foundation`；按 [公共约定](../../../docs/contracts.md) 交付。

## Capabilities

### New Capabilities

- `serial-route-service`：双向协议、路线事务、幂等执行受理、MCU 倒计时、状态结果查询、`CALIBRATE` 持久化/DIAG 透传与历史 USB 重连回归。

### Modified Capabilities

无。

## Impact

- 源入口：仓库 `exp_2/task4/serialfix/usart1_log_path.patch`、课程 board 串口初始化、task8 CMSIS 队列/线程用法。
- 实现入口：`project/firmware/src/serial/`、`project/firmware/src/mission/route_store.*`、`project/tests/protocol/`。
- 交付：协议实现、同向测试向量、模拟端及 `project/evidence/host/protocol/`；课程历史固件继续保留。
