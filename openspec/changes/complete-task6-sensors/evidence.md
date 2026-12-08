# 证据摘要：task6

## 1. 四产品构建

| 产品 | BIN 大小 | SHA-256 | 静态 |
| --- | ---: | --- | ---: |
| `course_light` | 149,172 B | `e993505a9d8262830668469a61b7b57a39f2d45d69855810cb43e784f21f5954` | 33/33 |
| `course_gas` | 149,180 B | `c5db5b9262f9580ff96ce76a0b2f35acb668c96acc81c1c6bbec557a015f9ab2` | 33/33 |
| `course_bme280` | 153,740 B | `accfa056f8d65a7787aeae1065747711dff442e7fb08ce8110ee0e7ebebd63d1` | 39/39 |
| `course_pm25` | 149,412 B | `9d3fbcbeddbbc47bcc363e293d7353ca9009de28433a4c10897fc2f479bed4af` | 35/35 |

- 堆：四产品均由 `__heap_end - __heap_start` 决定，约 83,680–83,728 B。
- 串口：USART1 PA9 TX / PA10 输入，115200 8N1，轮询，无 DMA。

## 2. 模拟传感器串口

### 2.1 光照

会话 `20261208_163109_COM9`（08:31:09–08:32:25）：

```text
light:100%
light:100%
...
```

会话 `20261208_163241_COM9` 的 UTC 08:32:47.930 为 `light:96%`，08:32:48.083 为 `light:100%`；此后持续 100%，遮挡无变化。另一会话 `20261208_163109_COM9` 从首条起即为 100%。固件未改；`LDR_ADC1`→PA5 实际连接未知。

### 2.2 气体

会话 `20261208_163551_COM9`：

```text
gas_value:2%
gas_value:2%
gas_value:3%
...
```

用户确认 MQ2 实板通过；数值是 ADC 比例，不是 ppm 标定。

### 2.3 PM2.5

会话 `20261208_164049_COM9`：

```text
pm25_value:210.02
pm25_value:199.31
pm25_value:193.19
...
```

用户确认 PM2.5 实板通过；数值范围约 188–220，未做现场标定。

## 3. BME280

### 3.1 原 bin 失败

`20261208_163849_COM9`：

```text
bme280: write reg 0xE0 failed (5)
bme280: reset failed
bme280:invalid
```

原因：旧 I2C 库用普通 `i2c_flag_clear(I2C_ADDR7F_FLAG)` 清只读 ADDR7F 标志。

### 3.2 i2cfix 部分成功

`20261208_164400_COM9`：

```text
bme280: chip id 0x60
bme280: init done
bme280:pressure:1024.63 hPa temperature:32.41 C
bme280:pressure:1271.44 hPa temperature:189.30 C
bme280: read reg 0xF7 failed (6)
bme280: read reg 0xF7 failed (10)
bme280: read reg 0xF7 failed (1)
```

这些失败出现在读 `0xF7` 数据阶段，表现为总线忙/等待失败；错误码 6/10/1 的具体阶段仍需结合驱动逐项解释。

另一次 `20261208_165151_COM9` 重新上电后：

```text
bme280: write reg 0xE0 failed (1)
bme280: reset failed
```

### 3.3 二版 i2c_run

`course_bme280_i2c_run.bin` 154,812 B，SHA-256 `5b3589faed2166297e4590566a0423a389eccf51cb41b31c229cc695b22bc13b`。包含短临界区、总线恢复、量程检查；已编译，持续实板稳定性未确认。

只读复核：N>2 读 6 字节的尾部 `size==3` 分支连续等待 TDC 两次，再 STOP 后读 2 字节；该顺序与 Bosch 手册图 11-7 不一致，待修/待验。

## 4. 结论边界

- 通过：MQ2、PM2.5（用户实板 + 串口连续输出）。
- 未通过/未解决：光照首条 96%、随后 100% 并持续，LDR_ADC1→PA5 未知。
- 部分/未解决：BME280 初始化可成功，但 189.30 °C、failed 6/10/1、reset failed 1、N>2 双 TDC。
- 构建/静态：四产品全部完成；实板：MQ2、PM2.5 通过，光照未通过，BME280 待稳定。
