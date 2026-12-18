# RFStation 的 Si4464 驱动

该组件从 Zak Kemble 的 Si446x 库移植到 ESP-IDF，RFStation 使用两颗 Si4464-B1B。每颗芯片有独立的 SPI 设备、互斥锁、配置和回调。应用在任务上下文轮询芯片，无需 GPIO 中断。

## 板级配置

| 参数 | R0 | R1 |
|---|---|---|
| SPI 主机 | SPI2_HOST | SPI3_HOST |
| MOSI → SDI | GPIO10 | GPIO17 |
| MISO ← SDO | GPIO8 | GPIO15 |
| SCLK / CS / nIRQ | 9 / 7 / 11 | 16 / 14 / 18 |
| 配置表 | [radio_config.h](include/radio_config.h) | [radio_config1.h](include/radio_config1.h) |
| 信道 0 / 调制 | 433 MHz / OOK | 915 MHz / 2FSK |

两份配置均使用 30 MHz 晶振、10 ksym/s 和默认 250 kHz 信道间隔。R0 和 R1 可独立设置基频及步进，也可以设为同一频率。步进设为 0 时固定频率。做收发测试时，应在对端选择相同的载频、调制、同步字和包格式。

`Si446x_setFrequency(dev, hz)` 按 [Si4464 数据手册表 14](https://www.silabs.com/documents/public/data-sheets/Si4464-63-61-60.pdf#page=32) 选择分频器，支持 119–159、177–319、353–479、705–960 MHz。驱动同步设置接收中频、发射频偏及 VCO 校准参数，回读寄存器确认写入。绝对频率模式下，应用先计算目标频率，再调用该函数，随后 `Si446x_RX` 和 `Si446x_TX` 的硬件信道参数必须为 0。写入中途失败时需重新设置频率后才能收发。实际工作频段还取决于板上匹配网络和天线。

板上 SDN 未接到 MCU，配置填 `-1`。请确认实物的 SDN 在正常工作时为低电平，且 X3、X4 实装为 30 MHz。原理图中这两颗晶振的采购字段与标注值有冲突。详见 [Si4464 数据手册第 3.3.2 节及第 9 节](https://www.silabs.com/documents/public/data-sheets/Si4464-63-61-60.pdf)。

无线电使用手动片选和 4 MHz SPI。驱动保留 `SPI_DMA_DISABLED`，避免早期调试中无线电 SPI DMA 和 LCD DMA 同时工作时出现的显示问题。

## 初始化和错误处理

`Si446x_init(&config)` 返回句柄。驱动检查启动表边界、SPI、CTS、芯片型号（`0x4464`）和芯片错误状态。初始化失败会释放本次申请的资源并返回 `NULL`。R1 的配置示例如下。

```c
#include "si446x.h"
#include "radio_config1.h"

static const uint8_t radio1_profile[] = RADIO_CONFIGURATION_DATA_ARRAY_1;

si446x_handle_t init_radio1(void)
{
    const si446x_config_t config = {
        .spi_host = SPI3_HOST,
        .pin_mosi = 17, .pin_miso = 15, .pin_sclk = 16,
        .pin_cs = 14, .pin_sdn = -1, .pin_irq = 18,
        .spi_clock_speed_hz = 4000000,
        .rf_config = radio1_profile,
        .rf_config_size = sizeof(radio1_profile),
    };
    return Si446x_init(&config);
}
```

R0 使用默认配置表，`rf_config` 和 `rf_config_size` 均可省略。自定义表需要提供包含末尾零字节在内的完整长度。初始化前在 `si446x_config_t` 中注册所需的回调和 `user_data`。停止所有访问后再调用 `Si446x_deinit(dev)`。

## 收发流程

1. 在任务内用 `Si446x_RX(dev, channel)` 启动单包接收，并定期调用 `Si446x_SERVICE(dev)`。建议轮询间隔 5 至 10 ms。两者成功时返回 1，失败时返回 0。
2. 在 `cb_rxcomplete` 中用 `Si446x_read(dev, buffer, length)` 读取有效载荷，检查返回值后再交给上层。回调中的 RSSI 在同步字检测时锁存。CRC 错误、长度非法或同步后 250 ms 未收到完整包会触发 `cb_rxinvalid`。如需持续接收，每次处理完有效包或无效包后都要重新调用 `Si446x_RX`。
3. `Si446x_TX(dev, data, len, channel, SI446X_STATE_RX)` 返回 1 表示已提交。芯片发送完成后自动回到 RX。收到 `PACKET_SENT` 并经 `Si446x_SERVICE` 处理后，驱动调用 `cb_sent`。这个事件能确认本机完成发送，无法确认对端收到数据。
4. 在发送完成前，驱动拒绝重复发送、重新启动接收、进入休眠和修改包格式。发送超过 250 ms 未完成、SPI 通信失败或发生芯片错误时，`Si446x_SERVICE` 返回 0。应用应结束本次等待，检查设备并根据当前模式恢复接收。

回调在调用方任务内同步执行，设备锁可递归获取。回调中可以读 FIFO 和重新启动接收。避免在回调内等待其他任务或阻塞写 USB。扫描时用 `Si446x_getRSSI(dev)` 获取当前 RSSI，丢弃错误值 `SI446X_RSSI_INVALID`。

## 包格式

`Si446x_setPacketProfile(dev, fixed_len, sync_word)` 会停止当前接收并清空 FIFO。返回 1 后按需重新调用 `Si446x_RX`。如果写入配置时发生错误，应重新应用整份配置，驱动会阻止使用部分写入的配置收发。

| 参数 | 传输格式 |
|---|---|
| `fixed_len = 0`（默认） | 一字节长度 + 1 至 63 字节载荷 + 硬件 CRC。长度只计算载荷。 |
| `fixed_len = 1..63` | 固定字节数的载荷 + 硬件 CRC。没有长度前缀，发送长度必须匹配。 |
| `sync_word = SI446X_DEFAULT_SYNC_WORD` | 默认 `0xB42B`，按寄存器顺序依次写入 `B4` 和 `2B`。每个同步字节的最低有效位先发送。 |

收发各有 64 字节 FIFO。可变长度包保留长度前缀，因此两种模式都使用 `SI446X_MAX_PACKET_LEN = 63` 的接口上限。TX 和 RX 分别设置字段长度，发送短包不会缩小接收上限。重新生成 WDS 表时，请保留两份表中的包字段、CRC、同步锁存、FRR 和中断设置。可参考 [AN626](https://www.silabs.com/documents/public/application-notes/AN626.pdf) 和 [B1B 芯片勘误](https://www.silabs.com/documents/public/errata/Si4x6xB1B-Si4438B1CErrata.pdf)。

## 验证

从 `Software/RFStation-P4` 目录运行 `python tests/driver/run.py`。脚本用主机 GCC 编译实际驱动，并在模拟 SPI 外设上检查双配置表、各种载荷长度、收发回调、格式切换和故障恢复。

此前板上联调已确认基本 SPI 通信、芯片信息、ADC 读数和 LCD 共存。新包格式、无线收发和多任务时序仍需使用实物验证。
