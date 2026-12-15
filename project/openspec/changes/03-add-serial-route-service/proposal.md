# Proposal

## Why

现有固件通过 USART1 打印日志，接收器处于关闭状态。绘图路线需要完整上传、受理确认、脱线运行和重连回读，因此建立可校验、可重试的双向命令服务。

## What Changes

- 开启 PA10 RX，加入有界收发、分帧与 CRC、错误恢复和响应关联。
- 实现暂存路线 BEGIN/POINT/COMMIT，完整校验后原子提交。
- 管理上电会话、请求去重、EXECUTE 受理及 MCU 2 秒倒计时，提供 STOP 和状态回读。
- 暴露标定命令与结果分页接口，便于 02、04、05、06 接入。
- 依赖 `01-establish-controller-foundation`；按 [公共约定](../../../docs/contracts.md) 交付。

## Capabilities

### New Capabilities

- `serial-route-service`：双向协议、路线事务、幂等执行受理、脱线倒计时和状态结果查询。

### Modified Capabilities

无。

## Impact

- 源入口：仓库 `exp_2/task4/serialfix/usart1_log_path.patch`、课程 board 串口初始化、task8 CMSIS 队列/线程用法。
- 实现入口：`project/firmware/src/serial/`、`project/firmware/src/mission/route_store.*`、`project/tests/protocol/`。
- 交付：协议实现、同向测试向量、模拟端及 `project/evidence/host/protocol/`；课程历史固件继续保留。
