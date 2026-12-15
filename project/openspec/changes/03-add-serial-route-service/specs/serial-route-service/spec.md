# Spec Delta

## Purpose

为路线编辑工具与下位机提供版本化双向串口服务，确保完整路线经校验后提交、执行请求得到稳定关联的受理结果，并在脱线自主运行后通过重连查询同次任务的状态与采样记录。

## ADDED Requirements

### Requirement: 校验串口输入并恢复帧同步

系统 SHALL 按公共约定 v1 在 115200 8N1 下接收带会话、请求号和 CRC 的有界帧，校验版本、字段、类型与范围，并提供关联响应和可恢复错误。

#### Scenario: 分包和粘包

- **WHEN** 一个请求分多次到达或多个请求合并到达
- **THEN** 系统按完整帧逐一解析并返回对应请求号的响应

#### Scenario: 损坏或超长帧后收到有效帧

- **WHEN** 坏 CRC、超过 256 字节或字段非法的输入后接有效请求
- **THEN** 系统记录错误并恢复帧同步，有效请求正常处理，已有路线保持有效

### Requirement: 完整路线原子提交

系统 SHALL 使用独立暂存路线接收 2–32 个点，在所有点和参数通过校验、路线 CRC 匹配后原子替换当前路线；活动任务期间的路线修改返回 BUSY，提交保留待解除的故障锁存。

#### Scenario: 缺点或校验失败

- **WHEN** COMMIT 时存在缺失点或路线 CRC 错误
- **THEN** 系统返回 INCOMPLETE 或 ROUTE_CRC，保留之前已提交路线和结果

#### Scenario: 有效提交与响应重试

- **WHEN** 完整有效路线 COMMIT 成功后同一请求重传
- **THEN** 系统返回同一路线 ID、点数和 CRC，保持一次提交的状态

#### Scenario: 运行期间修改

- **WHEN** countdown 或 running 状态收到上传或标定运动请求
- **THEN** 系统返回 BUSY，继续当前任务

### Requirement: 会话及请求重试保持执行唯一

系统 SHALL 通过上电会话、请求号和 route_id/run_id 识别重试，重复受理同次执行时返回原运行身份及当前状态；请求号与内容冲突时返回 REQUEST_CONFLICT，过期运行号返回 STALE_RUN。

#### Scenario: 执行 ACK 丢失

- **WHEN** 同一 EXECUTE 在 countdown、running 或终态再次到达
- **THEN** 系统返回相同 run_id 和当前状态，保持第一次执行的截止时间与执行次数

#### Scenario: 较旧运行号再次到达

- **WHEN** 后续任务已受理后收到更早的 run_id
- **THEN** 系统返回 STALE_RUN 并保留当前任务

#### Scenario: 请求号内容冲突

- **WHEN** 相同会话和请求号携带不同内容
- **THEN** 系统返回 REQUEST_CONFLICT 并保持原请求的效果

### Requirement: MCU 掌握启动与取消时序

系统 SHALL 在 EXECUTE 校验成功且受理 ACK 发出后由 MCU 计时 2000 ms，倒计时结束后交付运动执行；STOP 在倒计时与运行中优先触发停车并进入 cancelled。

#### Scenario: 倒计时中拔出 USB

- **WHEN** MCU 发出执行受理响应后用户拔掉 USB 且电池持续供电
- **THEN** MCU 按原定时刻启动，任务执行和结果驻留继续

#### Scenario: 倒计时 STOP

- **WHEN** 倒计时截止前收到有效 STOP
- **THEN** 系统保持停车并进入 cancelled，随后到达原截止时间时维持该状态

#### Scenario: 受理响应发送失败

- **WHEN** EXECUTE 的 ACK 在有界发送期限内发送失败
- **THEN** 系统进入 fault，输出停车并可经 STATUS 查询原因

### Requirement: 重连回读与复位待机

系统 SHALL 通过 STATUS 和 RESULT 返回运行身份、状态、分页记录与容量信息；复位后清空 RAM 路线、结果、会话和标定并保持停车。

#### Scenario: 同次上电重连

- **WHEN** 任务完成后工具重新连接并查询同 run_id
- **THEN** 系统返回 completed、摘要及仍驻留的采样和估计轨迹

#### Scenario: 任务中复位

- **WHEN** MCU 在倒计时或运行期间复位
- **THEN** 输出停车并进入 idle，STATUS 显示空会话与空路线，工具提示重新上传

### Requirement: 通信负载受限且停车可受理

系统 SHALL 对 RX/TX 和命令队列设定容量，保留控制响应和 STOP 处理机会，限制遥测频率并报告溢出计数。

#### Scenario: 遥测与上传拥塞

- **WHEN** TX 队列满且收到合法 STOP
- **THEN** 控制线程在下一周期应用停车，遥测按策略丢弃并计数，响应在有界期限内回传
