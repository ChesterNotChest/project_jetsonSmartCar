# Spec Delta

## Purpose

为路线编辑工具与下位机提供版本化双向串口服务，确保完整路线经校验后提交、执行请求得到稳定关联的受理结果，默认 USB 连接与可选脱线运行下均可查询同次任务状态与采样记录，并转发 `CALIBRATE SAVE/LOAD/DEFAULTS/DIAG` 持久化与诊断动作。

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

- **WHEN** countdown 或 running 状态收到上传、标定运动、`CALIBRATE SAVE`、`CALIBRATE LOAD` 或 `CALIBRATE DEFAULTS` 请求
- **THEN** 系统返回 BUSY，继续当前任务且 Flash 保存页保持原内容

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

#### Scenario: 持久化动作重试幂等

- **WHEN** `CALIBRATE SAVE` 的请求因 ACK 丢失以相同请求号与相同内容重试，或以新请求号在载荷未变化时再次发送
- **THEN** 相同请求号返回缓存的原 `SAVE` 响应；新请求号返回相同 `SAVE|generation|calibrated`（`DIAG` 的 schema/len/slot/CRC 亦不变），且不额外擦写 Flash 页或递增 generation

### Requirement: MCU 掌握启动与取消时序

系统 SHALL 在 EXECUTE 校验成功且受理 ACK 发出后由 MCU 计时 2000 ms，倒计时结束后交付运动执行；STOP 在倒计时与运行中优先触发停车并进入 cancelled。

#### Scenario: 默认 USB 连接与可选脱线倒计时

- **WHEN** MCU 发出执行受理响应后默认保持 USB 连接，或在可选脱线验收中拔出 USB 且电池持续供电
- **THEN** 两种路径下 MCU 均按原定时刻启动，任务执行、采样与结果驻留继续；默认 USB 路径可继续查询状态并在终态分页读取结果

#### Scenario: 倒计时 STOP

- **WHEN** 倒计时截止前收到有效 STOP
- **THEN** 系统保持停车并进入 cancelled，随后到达原截止时间时维持该状态

#### Scenario: 受理响应发送失败

- **WHEN** EXECUTE 的 ACK 在有界发送期限内发送失败
- **THEN** 系统进入 fault，输出停车并可经 STATUS 查询原因

### Requirement: 重连回读与复位待机

系统 SHALL 通过 STATUS 和 RESULT 返回运行身份、状态、分页记录与容量信息；复位后清空 RAM 路线、结果与会话并保持停车，标定由启动自动加载 Flash 最新有效记录恢复。

#### Scenario: 同次上电重连

- **WHEN** 任务完成后工具重新连接并查询同 run_id，或默认 USB 连接下任务完成直接查询结果
- **THEN** 系统返回 completed、摘要及仍驻留的采样和估计轨迹

#### Scenario: 任务中复位

- **WHEN** MCU 在倒计时或运行期间复位
- **THEN** 输出停车并进入 idle，STATUS 显示空会话与空路线，路线需重新上传；Flash 有效标定自动加载使 STATUS 的 calibrated 为 1，工具通过 `CALIBRATE DIAG` 显示保存记录并保留路线重传流程

#### Scenario: 复位后标定自动加载

- **WHEN** 已显式 `CALIBRATE SAVE` 的控制器复位后重新连接，零 session STATUS 与 OPEN 完成绑定
- **THEN** STATUS 报告 `calibrated=1`，`CALIBRATE DIAG` 返回最新 schema/len/generation/slot/CRC 与两页有效标志，窗口无需重新上传标定即可提交并执行路线

### Requirement: CALIBRATE 持久化与 DIAG 透传

系统 SHALL 使用既有 `CALIBRATE` verb 转发 `SAVE`、`LOAD`、`DEFAULTS`、`DIAG` 动作并按 `docs/contracts.md` 扩展节返回精确字段；`SAVE` 仅在待机停车、四轮停稳且已 `CHECK` 通过时写入双页 Flash，写失败保留旧页并返回 `FLASH_IO`；`LOAD` 无有效记录返回 `NO_SAVED`；`DEFAULTS` 仅恢复 RAM 默认值不写 Flash并沿用 `DEFAULTS|0` 响应；`DIAG` 任意状态只读返回两页有效标志、schema/len/generation/slot/CRC 与 RAM 标定状态。

#### Scenario: SAVE/LOAD/DEFAULTS/DIAG 响应字段

- **WHEN** 在合法状态依次发送 `CALIBRATE SAVE`、`LOAD`、`DEFAULTS`、`DIAG` 并携带重试
- **THEN** 响应字段依次为合同扩展节定义的 `SAVE|generation|calibrated`、`LOAD|generation|calibrated`、`DEFAULTS|0`、`DIAG|schema|length|generation|slot|crc32|slot0_valid|slot1_valid|cal_ver|complete|calibrated|verified_mask|fault`，`crc32` 为 8 位大写十六进制，`SAVE` 重试返回原响应

#### Scenario: 保存失败与前置条件错误

- **WHEN** 在非待机停车、活动任务/测试或运动未停稳时发送 `SAVE`/`LOAD`/`DEFAULTS`，在未校准/参数不完整/故障时发送 `SAVE`，或 Flash 擦写/校验失败，或在无有效页时发送 `LOAD`
- **THEN** 返回对应 `BUSY`、`INCOMPLETE`、`FAULT`、`FLASH_IO` 或 `NO_SAVED`，旧有效页与 RAM 标定状态保持，`DIAG` 的页有效标志与最新记录可核对

#### Scenario: 默认 USB 与可选脱线路径

- **WHEN** 默认保持 USB 连接执行完整标定、路线、采样与结果流程，或按可选验收在倒计时/运行期间拔线后重连
- **THEN** 默认路径连续查询工作正常；可选脱线路径重连同会话读取同 run_id 结果，复位后空 token 与自动加载 `calibrated` 状态被正确区分

### Requirement: 通信负载受限且停车可受理

系统 SHALL 对 RX/TX 和命令队列设定容量，保留控制响应和 STOP 处理机会，限制遥测频率并报告溢出计数。

#### Scenario: 遥测与上传拥塞

- **WHEN** TX 队列满且收到合法 STOP
- **THEN** 控制线程在下一周期应用停车，遥测按策略丢弃并计数，响应在有界期限内回传
