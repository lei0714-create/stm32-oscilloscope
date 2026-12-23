# STM32 便携式示波器与频谱分析仪

基于正点原子战舰 STM32F103ZET6 开发板的单通道数字示波器，课程设计项目。

没有外扩模块：被测信号从 PA1（ADC1_IN1）输入，波形、频谱和测量结果显示在板载 4.3 寸 800×480 TFT 上。板载 DAC 可以从 PA4 输出正弦波、方波、三角波，用一根杜邦线把 PA4 和 PA1 连起来就能在没有任何仪器的情况下自检。

## 主要功能

- **高速采样**：TIM3 TRGO 硬件触发 ADC1，DMA1 循环搬运 1024 点；采样率 100 SPS 到 800 kSPS 共 7 档，最高约 857 kSPS 由 12 MHz ADCCLK 和 1.5 周期采样时间决定。
- **自动时基**：根据测得的频率自动选择让一屏约 5 个周期的采样率，换档后等待新数据填满窗口再重新评估。
- **触发**：自动电平（峰峰值中点）或手动电平（约 0.165 V 步进），支持上升沿/下降沿；用中点迟滞找边沿，再把边沿循环左移到窗口前部第 48 点。
- **测量**：峰峰值、交流有效值、频率、占空比；频率和占空比用相邻采样点直线插值（Q8 定点）细化边沿时刻，不依赖浮点。
- **时域与频谱双页**：时域画 256 点折线（1024 点每 4 点取 1 点）；频谱为 1024 点整数 FFT（Hann 窗），64 根柱子显示在 100 Hz 起的对数频率轴上，标出主峰频率、采样率和频率分辨率。
- **自检信号源**：PA4 DAC 输出 500 Hz / 1 kHz / 2 kHz / 4 kHz / 8 kHz 正弦、方波、三角波（16.16 相位累加器，64 点查表）。
- **波形存储**：FatFs 跑在板载 SPI NOR Flash 上（NM25Q128/W25Q 系列），KEY1 保存当前帧到 `wave.bin`，KEY2 读回并冻结显示，再按一次恢复实时。
- **掉电保存设置**：触发电平/边沿、DAC 波形/频率存在 SPI Flash 的配置扇区。

## 效果展示

| 时域页 | 频谱页 |
|---|---|
| ![时域波形](docs/screenshots/time_domain.jpg) | ![频谱](docs/screenshots/spectrum.jpg) |

两块屏都是板载 DAC 输出的约 500 Hz 正弦波经 PA4→PA1 短接自环采到的结果：左图显示 100 kHz 采样率下的时域波形与 Vpp/RMS/频率/占空比读数，右图为同一信号的 1024 点 FFT（64 根对数轴频柱，主峰落在基频附近）。

## 硬件与接线

| 项目 | 说明 |
|---|---|
| 主控 | STM32F103ZET6（72 MHz，512 KB Flash，64 KB RAM） |
| 屏 | 正点原子 4.3 寸 TFT，800×480，FSMC 8080 并口 |
| 信号输入 | PA1 / ADC1_IN1（板载 RV1 电位器或外部信号） |
| DAC 输出 | PA4 / DAC_OUT1 |
| SPI Flash | SPI2：PB12 CS、PB13 SCK、PB14 MISO、PB15 MOSI（板载 NM25Q128） |
| 按键 | KEY0=PE4、KEY1=PE3、KEY2=PE2（低有效）、WK_UP=PA0（高有效） |
| 调试 | SWD：PA13 SWDIO、PA14 SWCLK、GND、3.3V |

自检接法：PA4 与 PA1 用杜邦线短接。

## 按键

主界面：

| 按键 | 操作 | 效果 |
|---|---|---|
| KEY0 | 短按（0.04–3.8 s） | 切换 DAC 波形：正弦 / 方波 / 三角 |
| KEY0 | 长按 3.8 s 以上 | 切换 DAC 频率：500 / 1000 / 2000 / 4000 / 8000 Hz |
| KEY1 | 按一下 | 保存当前波形到 Flash |
| KEY2 | 按一下 | 读回波形并冻结显示，再按一次恢复实时 |
| WK_UP | 短按 | 时域页 / 频谱页切换 |
| WK_UP | 长按 0.8 s 以上 | 进入触发设置态（KEY1 降电平、KEY2 升电平、KEY0 短按切边沿、长按 1.2 s 回自动，WK_UP 退出） |

完整界面文字和操作步骤见 [docs/操作说明.md](docs/操作说明.md)。

## 目录结构

| 路径 | 内容 |
|---|---|
| `Core/Src/bsp_adc.c` `bsp_adc.h` | TIM3 + ADC1 + DMA1 采样、自动时基、触发对齐、测量分析 |
| `Core/Src/bsp_dac.c` `bsp_dac.h` | DAC 查表波形源、相位累加器、TIM6 更新中断 |
| `Core/Src/bsp_fft.c` `bsp_fft.h` | 1024 点整数基 2 FFT、Hann 窗、对数频率轴分箱 |
| `Core/Src/bsp_store.c` `bsp_store.h` | FatFs 文件系统封装、wave.bin 存取、根目录列出 |
| `Core/Src/bsp_cfg.c` `bsp_cfg.h` | 配置扇区保存/读取（触发电平、边沿、DAC 设置） |
| `Core/Src/bsp_info.c` `bsp_info.h` | SPI Flash JEDEC ID 读取与型号识别 |
| `Core/Src/spi.c` `norflash.c` | SPI2 驱动与 SPI NOR Flash 驱动（4 字节地址模式） |
| `Core/Src/lv_port.c` `lv_port.h` | LVGL 显示/输入移植（LCD 刷新缓冲、触摸暂未启用） |
| `Core/Src/freertos.c` | 任务、LVGL 界面、按键状态机主循环 |
| `FATFS/` `Middlewares/Third_Party/FatFs/` | FatFs R0.11 与 flash 磁盘层（`flash_diskio.c`） |
| `Middlewares/Third_Party/lvgl/` | LVGL 8.1.1 |
| `Drivers/` | STM32F1 HAL 与 CMSIS |
| `MDK-ARM/` | Keil 工程 `scope.uvprojx` |
| `docs/` | 原理说明、操作说明、调试案例集 |

## 编译与烧录

环境：Keil MDK 5.39 + Arm Compiler 6.21（armclang）。工程预置在 `D:\new-MDK5.39` 的安装位置，但原理上 MDK 5.39 以上都可以。因为链接体积约 30 万字节，需要 MDK Community 许可（免费非商业，可在线激活）或正式许可；MDK Lite 的 32 KB 上限装不下 LVGL。生成代码来自 STM32CubeMX 6.3.0 与 STM32F1 HAL V1.8.7（`scope.ioc` 随仓库提供）。

1. 用 Keil 打开 `MDK-ARM/scope.uvprojx`，目标名 `scope`；
2. Rebuild（0 Error，实测 Code 265648 + RO-data 20984 + RW-data 236 ≈ 280 KB Flash，RW+ZI 约 59 KB RAM）；
3. 用 ST-Link V2 通过 SWD 连接板子，在 `Options for Target → Debug` 里选 `ST-Link Debugger`，Port 选 SW，勾选 `Reset and Run`，下载即可。

注意：仓库没有包含 `.uvoptx`（里面记录的是个人探针序列号和调试器设置），首次打开需要用上面的步骤选一次 ST-Link。命令行烧录方式为：

```
UV4.exe -f MDK-ARM/scope.uvprojx -t scope -j0 -o flash.log
```

也可以直接用 MDK 5.39 打开 `scope.ioc` 重新生成外设初始化代码（注意工程里已手改过的时钟、时基等配置会被覆盖，请先备份）。

## 文档

- [docs/原理说明.md](docs/原理说明.md) —— 从 ADC 采样、DMA、触发、测量、自动时基、DAC、FFT 到 FatFs 存储的原理与公式
- [docs/操作说明.md](docs/操作说明.md) —— 界面布局、按键、自检步骤、屏幕文字含义
- [docs/调试案例集.md](docs/调试案例集.md) —— 调试过程中踩过的坑与定位过程（HAL 外设初始化非幂等、SPI Flash 擦除、栈溢出、自动时基延迟等）

## 已知限制

- 最高采样率 800 kSPS，没有 1 MSPS 档（ADC 时钟 12 MHz 时最短转换时间约 1.17 µs）。
- 频谱为 1024 点单帧 FFT，未做平均/重叠；频率高于当前采样率一半时会出现混叠。
- FatFs 卷为 128 KB（256 个 512 字节扇区，`FLASH_SECTOR_COUNT 256`），`_CODE_PAGE 437`、LFN 关闭，不支持中文文件名；触发电平/边沿与 DAC 设置存在卷之后的 4 KB 配置扇区（sector 32）。
- 8 kHz 正弦每周期只有 8 个表点，形状会偏锯齿，属于 64 点表的限制。
- 参数设置写在同一片 SPI Flash 的配置扇区，未做双备份；掉电瞬间正在擦写会有丢配置的风险。

## 第三方组件

- STM32F1xx HAL Driver、CMSIS —— ST 与 Arm 的许可文件在原目录中
- FreeRTOS —— MIT License（`Middlewares/Third_Party/FreeRTOS/`）
- LVGL 8.1.1 —— MIT License（`Middlewares/Third_Party/lvgl/`）
- FatFs R0.11（ChaN） —— 见 `Middlewares/Third_Party/FatFs/` 中的许可说明（本项目采用其免费许可条款）

## License

本仓库中自行编写的代码与文档采用 MIT License，见 [LICENSE](LICENSE)。第三方组件的版权与许可归各自作者所有。
