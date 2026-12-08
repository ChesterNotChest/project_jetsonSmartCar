# Spec Delta

## Purpose

定义课程任务 2 在 OpenHarmony 轻量系统上使用课程附件构建、烧录并观察启动现象的能力，同时明确事后记录、用户实板观察与未决硬件条件之间的证据边界，防止把编译成功或单次观察扩大为完整验收。

## ADDED Requirements

### Requirement: 记录必须明确标注为事后归类

任务 2 记录 SHALL 在每个入口说明这是事后补记，并按构建、静态检查、用户实板观察、未解决项分别标注来源；MUST NOT 把事后补记写成先计划后实现。

#### Scenario: 审阅记录时能识别来源

- **WHEN** 审阅 proposal、design 或 tasks
- **THEN** 文档明确写出“2026-12-08 事后归类”，且每项关键结论标注是构建、用户观察还是未决项

#### Scenario: 用户观察不被扩写

- **WHEN** 只有“用户从观察孔看到 LED 频闪”这一条实板事实
- **THEN** 记录保留为用户实板确认，不写成串口日志、周期测量或四轮功能验收

### Requirement: 课程附件必须作为任务 2 的输入基线

任务 2 MUST 以课程附件的 `vendor/` 与 `device/` 为代码输入，记录文件数、路径关系与职责映射；MUST NOT 用旧 ZIP、历史 `car_*` 产物或官方 `at32f403a_demo` 替代课程产品构建。

#### Scenario: 798 文件附件被记录

- **WHEN** 盘点课程附件
- **THEN** 记录 `vendor/` 603 个、`device/` 195 个、合计 798 个文件，并保留附件对比 JSON 路径

#### Scenario: 路径无交集与内容差异分别记录

- **WHEN** 比较课程附件与旧 ZIP
- **THEN** 记录规范化路径交集为 0、按职责映射 96 对（1 对字节相同、9 对仅换行差异、86 对内容不同），不写“全部内容不同”或“完全无关”

### Requirement: 课程产品构建必须产出可识别固件

课程附件构建 MUST 产出 `HIHOPE-HH-SLHSP104` 产品 BIN，并记录大小与 SHA-256；若完整构建日志未保留，MUST 明确标为证据缺口。

#### Scenario: 固件产物可追溯

- **WHEN** 检查任务 2 固件
- **THEN** `exp_2/task2/firmware/HIHOPE-HH-SLHSP104.bin` 存在，大小 148,780 字节，SHA-256 为 `d045636706ae3630bdbcce5c8e414d93a966b61a2fdee5fbec847432f4326e75`

#### Scenario: 工具链证据与课程产品分离

- **WHEN** 引用官方 `at32f403a_demo` 的 809/809 构建
- **THEN** 该证据只用于说明 ARM GCC 10.3 / Clang 15 / GN / Ninja 工具链可构建 OpenHarmony 产品，不被写成课程 `HIHOPE` 产品已构建

### Requirement: 烧录与启动观察必须由用户实板事实支撑

烧录记录 MUST 记录执行者、工具、端口、结果与观察；MUST NOT 把编译成功或用户单次观察写成完整实板验收。

#### Scenario: 用户完成烧录并观察

- **WHEN** 用户烧录任务 2 课程附件固件
- **THEN** 记录用户已烧录，并从观察孔看到 LED 频闪；同时注明没有该次串口抓包

#### Scenario: 没有串口日志时的结论上限

- **WHEN** 任务目录没有 `led on/off` 或启动串口日志
- **THEN** 结论范围为“用户观察到的频闪”；串口输出、500 ms 精度和全部外设状态未验证

### Requirement: 未确认的芯片与恢复能力必须保持未决

完整 MCU 型号、Flash/RAM 容量、选项字节和原固件可恢复备份 MUST 保持未决，直到有芯片读取或回读证据；镜像大小和链接脚本注释只作参考，当前回退条件未满足。

#### Scenario: 缺少完整型号与备份

- **WHEN** 记录硬件条件
- **THEN** 明确写出完整型号、Flash 容量、选项字节、原固件备份均未确认，烧录门禁未满足

#### Scenario: 容量结论保持未决

- **WHEN** 只有 148,780 字节 BIN 和链接脚本注释
- **THEN** BIN 大小和 `AT32F403AxC_FLASH.ld` 的 1000 KiB 注释只作参考，实板容量未确认

### Requirement: 任务 2 证据必须与其它任务隔离

任务 2 MUST 只链接本任务固件和附件对比证据；历史 `car_led`、`car_motor`、`car_encoder`、课程 LED 修复版和 task4 run 镜像归入其它任务产物。

#### Scenario: 历史产物被正确标注

- **WHEN** 文档引用历史 `car_*` 产物或 task3/task4 固件
- **THEN** 这些文件被标为历史/其它任务证据，不作为 task2 的构建成功或实板通过依据

#### Scenario: 固件哈希用于区分

- **WHEN** 比较 task2 BIN 与其它任务 BIN
- **THEN** 以 SHA-256 区分，不因文件大小相近就认定同一镜像
