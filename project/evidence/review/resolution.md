# 综合交付复核

本次审查由 DSH 与主代理共同完成。DSH 在后续验证阶段返回官方接口余额不足，主代理接续检查、修正和最终验证。完整命令为 `powershell -ExecutionPolicy Bypass -File project/verify.ps1`，最新结果与产物哈希见 `../index.json`。

| 发现 | 最终修正 | 验证 |
| --- | --- | --- |
| 首次连接请求号冲突、外部 OPEN 污染水位 | 保留单调请求水位，异 token 先拒绝，响应回显请求 token | protocol、interop、editor_c |
| Flash 空白页与损坏页错误码相混、DIAG 多余参数 | 区分空白/损坏；持久化动作校验零参数 | storage、protocol、interop |
| SAVE/LOAD 与任务/标定修改交错 | 运动线程执行，持久化挂起阻挡副作用命令，共用标定互斥锁 | firmware adapters、interop |
| TX 拥塞延迟 STOP 应答 | 独立优先槽与 pending STOP 重试；下一运动周期应用停车 | protocol 饱和队列用例 |
| LOAD/DEFAULTS/GET/DIAG 的线程栈不足 | 四线程各 4096 B；实际 GCC 10.3 `.su` 调用链加 libc/RTOS/间接调用预算门禁 | stack 的 2048 失败/4096 通过；`build/stack_usage.json` |
| 向导建议值停留在本地、转角建议方向有误 | 最终参数 SET/GET 校验、CHECK/SAVE 后保存 JSON；欠转增加转角比例、过转减小 | Windows wizard/物理参考测试；editor_c 复位读回修正参数 |
| 握手异常持有串口、复位后显示旧结果 | 任意握手异常关闭客户端；新 MCU 会话清空缓存与窗口结果 | connection_cleanup、reconnect_result、app_flow |
| 命令计数入队竞态、旧采样继续占用 | 入队前预占、失败回滚；STOP/故障/超时取消匹配 job | firmware adapters、missions |
| 静态资源表遗漏、优化符号被消除 | 逐 FILE 作用域核验真实 ELF 缓冲；required/optional 分别登记；本地诊断 ABI 显式保留 | foundation、build_tools、发布/诊断 ELF |
| 增量静态库成员顺序与构建时间影响哈希 | 构建前重建应用归档；SOURCE_DATE_EPOCH 与 GN 构建时间使用同一来源 | `build/reproducibility.json` 的 BIN/ELF/HEX/MAP 对比 |
| 历史 USB、打印、堆、OEN、编码器、ADC 问题 | DTR/RTS 两阶段打开与端口释放、打印保持中断、链接堆、CCTRL、四强向量、共享 ADC 和有界定时 | foundation/motion/sampling/USB 回归及 ELF 检查 |

原始审查报告保留发现时的代码快照。本表与最终验证结果用于交付复核；首次实板标定、距离/角度与 USB/传感器波形记录填写到 `evidence/hardware/`。

固件内的构建时间采用 `SOURCE_DATE_EPOCH`，默认取源码仓库 HEAD 的 Unix 提交时间；构建命令同时设置 GN 的 `ohos_build_time` 与 `ohos_build_datetime`。清单的 `generated_at` 记录实际构建时间，`build.source_date_epoch` 记录复现用时间来源。
