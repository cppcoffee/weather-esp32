# weather-esp32

[English](README.md) | 简体中文

ESP32-S3 + 2.9" 墨水屏（SSD1680，296×128）天气与 AI 语音面板（ESP-IDF / C）。支持 5 天预报、从当前小时起的 10 小时逐时预报、SNTP 时钟、本地温湿度气压监测、网页配网，以及本地唤醒（WakeNet）语音问答。

配套自建语音服务端见 [`xiaozhi-server-rs`](https://github.com/cppcoffee/xiaozhi-server-rs/blob/main/README.zh-CN.md)。

## 硬件与接线

以下接线对应「天气预报-esp32-v5」原理图，主控为 **ESP32-S3-WROOM-1-N16R8**（16 MB Flash、8 MB Octal PSRAM）。

| 模块 | 接线与配置 |
|---|---|
| 墨水屏（SSD1680，FPC2） | 24 针、单片选。SPI `SCK=7` `MOSI=6` `RST=17` `DC=16` `CS1=15` `BUSY=18`，供电 `3.3 V` |
| 音频（ES8311 + NS4150B） | I²S `BCLK=41` `MCLK=42` `WS=39`，`DOUT=38` 接 ES8311 的 `DSDIN`，`DIN=40` 接 `ASDOUT`。控制 I²C `SCL=11` `SDA=12`，ES8311 地址 `0x18`。`PA_EN=8` 高电平开启功放 |
| 板载传感器（AHT20 + BMP280） | I²C `SDA=4` `SCL=5`，供电 `3.3 V`。AHT20 地址 `0x38`，BMP280 的 `SDO` 接高，对应地址 `0x77` |
| 按键 | `GPIO21` 接 SW1（切页 / 长按 5 秒重新配网），`GPIO48` 接 SW4（语音唤醒 / 关闭对话）。两键按下接地，使用内部上拉 |
| 唤醒指示灯（蓝色 LED2） | `GPIO47` 经 `R55`（1 kΩ）驱动普通蓝灯，高电平点亮 |
| 电池与充电检测 | `VBAT_ADC=1`（`ADC1_CH0`，100 kΩ / 100 kΩ 分压），`PGOOD=13`（USB 接入时为低），`CHRG=14`（ETA6002 的 `STAT` 经反相，充电中为高、充满为低） |
| 充电指示灯（双色 LED1） | HSMF-C157 由 USB 5 V 供电。充电时橙色常亮，充满时绿色常亮，未装电池或充电超时时橙绿交替闪烁，拔掉 USB 后熄灭。SW3 关机时也能指示充电状态 |
| USB-C（J3） | `D−=19` `D+=20`，用于 USB Serial/JTAG 烧录和日志 |

- FPC2 的 12 脚为 CS1（原理图网络 `EPD_CS`），1 脚（CS2）留空。3 脚 RESE 经 R1（固定 0.47 Ω）接地。
- `GPIO33–37` 为 Octal PSRAM 预留。U1 下方的顶层测试焊盘引出 GPIO9、GPIO10；右侧从上到下依次为 GPIO2、UART0 TX（GPIO43）、UART0 RX（GPIO44）。串口使用 3.3 V 电平，TX/RX 方向以面板为准。
- 样机选用带保护板的单节聚合物软包锂电池，标称 3.7 V、2000 mAh。保护板输出正极（P+）接 BAT1 的 1 脚，输出负极（P−）接 2 脚。BAT1 为 PH2.0 两针接口，不采集电芯温度。
- ETA6002 的充电终止电压为 4.2 V，R12（2 kΩ）将快充电流设为约 500 mA。选购电池包时须确认其规格允许以 500 mA 充电至 4.2 V。
- SW3 控制 Q7（AO3401A）接通或断开主板电源，充电回路独立。开机时拔掉 USB，可由电池经 ETA6002 的 `SYS` 继续供电。
- V5 使用 ES8311 采集和播放，保持 `AUDIO_USE_ES7210_AEC=0`。采用 ES7210 的硬件变体可在 [audio.h](main/voice/audio.h) 中将其设为 `1`，启用硬件回采 AEC 和全双工 `realtime`。ES7210 复用音频 I²C、MCLK、BCLK 和 WS，数据输出接主控的 `DIN`，`MIC1` 接麦克风，`MIC3` 接功放输出分压回采。

## 编译与部署

环境要求：**ESP-IDF v6.0.2**。使用语音功能前，请先按 `xiaozhi-server-rs` 文档在局域网部署服务端并获取 OTA 地址。

用 USB 数据线连接板载 USB-C，将以下命令中的 `PORT` 替换为系统识别到的 USB Serial/JTAG 串口。

```bash
. ~/.espressif/tools/activate_idf_v6.0.2.sh
idf.py build
idf.py -p PORT flash
idf.py -p PORT monitor
```

- `idf.py flash` 会一并写入 `model` 分区（`build/srmodels/srmodels.bin`）。遇到语音模型异常时，先确认使用的是完整烧录命令。
- 已有 `sdkconfig` 时，`sdkconfig.defaults` 的改动需要手动同步。可以用 `idf.py menuconfig` 调整，也可以备份并移开 `sdkconfig` 后重新构建，让 ESP-IDF 按默认值生成配置。

## 配网与设置

1. **首次配网**：上电后连接开放热点 `weather-XXXXXX`（无密码），浏览器打开 `http://192.168.1.1`。
2. **表单设置**：
   - **Wi-Fi**：从扫描列表选择或手动输入 SSID 与密码。
   - **服务信息地址（OTA）**：必填（无默认值），填写局域网服务端地址，如 `http://192.168.1.2:8000/xiaozhi/ota/`（不可填 `localhost`）。
   - **天气城市**：留空按出口 IP 自动定位；填城市名则联网后用 Open-Meteo 搜索并采用首条结果，时钟使用该城市的时区。重名时可试用更精确的地名；查不到时保留并标记上次预报，不改用 IP 定位。屏幕字模不含该地名时显示「天气城市」。
   - **天气与室内提醒**：降水概率、室内高温和高湿阈值均可单独设置，留空关闭。降水看新鲜预报的下三个未来逐时点，温湿度根据最新的板载传感器读数判断；达到阈值时在天气页右下角显示提醒，不播放提示音。
3. 长按切页键 SW1 **5 秒**可重新配网。设备会清除 Wi-Fi 凭据，但保留语音地址和天气设置。修改天气设置也从这里进入，需要重新填写 Wi-Fi 凭据。
4. **调节音量**：默认 `80`（范围 `0–100`），可在语音对话中让助手调整，自动写入 NVS 持久保存。

## 日常使用

- 短按 SW1 切换 5 天预报和逐时预报，短按 SW4 唤醒或关闭语音对话。
- 说 **“小鹿小鹿”** 唤醒，回复播完后约 15 秒内可直接追问，播放中再说唤醒词可打断。说“退下 / 再见 / 拜拜”或静默超时后，设备会回到待机。
- **语音控制**：可以说“切到逐时预报”“切回五天预报”“切换页面”，也可以问“还剩多少电”“现在在充电吗”。电量是估算值；USB 已接入但未在充电不等同于已充满。
- **音乐（仅 AI 工具）**：先更新 `xiaozhi-server-rs`，再更新固件，在服务端 `[music].dir` 中放入 MP3、WAV 或 FLAC。可说「播放《中秋月》」「随机放一首」或「曲库里有哪些歌」。服务端的 `music_search` 负责查歌和随机选曲，设备工具 `self.audio_speaker.play_music` 用选中的 `id` 点播；说「播放音乐」或「下一首」则按原顺序播放一首。音乐在语音回复结束后开始；同一回合改选时只播放最后一次成功安排的曲目。可用原有唤醒方式打断，不会连续播放，也不增加按键手势。
- **网络电台（仅 AI 工具）**：在服务端安装 FFmpeg 并在 `[music.stations]` 配置电台名称和直播流地址后，可说「播放新闻广播」「随机放个电台」或「有哪些电台」。电台会持续播放，唤醒设备即可打断。
- **Wi‑Fi 信号**：天气页右上角、电池左侧的 Wi‑Fi 图标分三档；叉号表示未联网或信号不可读。每次取得 IP 后采样一次，保持联网时按配置间隔采样；断线时不读信号，图标状态变化时才重绘该区域。
- **自动更新**：联网后按设置的城市（默认按 IP 定位）拉取天气，并通过 SNTP 校时；本地传感器未接入时显示 `--`。语音助手也支持查询时间、天气、本地温湿度气压、设备状态及调音量。

### 采集间隔

可说「天气改为每 15 分钟更新」「室内传感器每 2 分钟采样」或「现在各项采集间隔是多少」。AI 通过 `self.device.set_poll_interval` 设置单项（例如 `{"source":"weather","seconds":900}`），通过 `self.get_device_status` 的 `poll_intervals_seconds` 查询。设置即时生效且重启后保留。

| 项目 | 默认间隔 | 可设范围 |
|---|---:|---:|
| 天气 `weather` | 30 分钟 | 5 分钟–6 小时 |
| 室内传感器 `sensor` | 10 分钟 | 30 秒–1 小时 |
| 屏幕 Wi‑Fi 信号 `wifi_rssi` | 30 秒 | 10 秒–10 分钟 |
| 电池电压 `battery` | 60 秒 | 30 秒–1 小时 |

天气请求失败仍按原规则退避；Wi‑Fi 重连后立即采一次，USB 或充电状态变化时仍会额外读取电量。AI 主动查询 Wi‑Fi 信号不受屏幕采集间隔限制。

## 常见排查

| 日志 / 现象 | 排查方式 |
|---|---|
| `voice unavailable` / `WakeNet requires PSRAM` | 检查 ES8311 接线和 Octal PSRAM 配置，并用 `idf.py flash` 写入包括 `model` 分区的完整镜像 |
| `service info URL not configured` | 重进配网页填写服务信息地址（OTA） |
| `server config unavailable` | 检查局域网服务端是否可达、OTA 接口是否返回 WebSocket 配置 |
| 屏幕显示激活码 | 按服务端提示输入激活码完成绑定 |

AI 可调用的设备工具在 [`main/mcp/device_mcp.c`](main/mcp/device_mcp.c) 统一注册，按时间、天气、传感器、设备状态、显示和音频分在 `main/mcp/tool_*.c`。工具共用的设备快照在 `main/mcp/device_snapshot.c`，小智协议适配仍在 `components/esp_xiaozhi/`。

开发规范与验证要求见 [`AGENTS.md`](AGENTS.md)。
