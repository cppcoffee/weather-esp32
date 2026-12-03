# weather-esp32

ESP32-S3 + 2.9" 墨水屏（SSD1680，296×128）天气与 AI 语音面板（ESP-IDF / C）。支持 5 天与未来 10 小时天气预报、SNTP 时钟、本地温湿度气压监测、网页配网，以及本地唤醒（WakeNet）语音问答。

配套自建语音服务端见 [`xiaozhi-server-rs`](https://github.com/cppcoffee/xiaozhi-server-rs)。

## 硬件与接线

需要 **ESP32-S3（16 MB Flash + Octal PSRAM）**，所有外设与开发板共地：

| 模块 | 接线（GPIO） |
|---|---|
| 墨水屏（SSD1680） | `SCK=38` `SDA(MOSI)=39` `RST=40` `DC=41` `CS1=42` `BUSY=21` `VCC=3V3` |
| 音频（ES8311 + NS4150B，可选加 ES7210 AEC） | `PA_EN=15` `DOUT=16` `WS=17` `DIN=18` `BCLK=9` `MCLK=10` `SCL=11` `SDA=12` |
| 传感器（AHT20+BMP280，可选） | `SDA=6` `SCL=7` `VCC=3V3`（固定地址 `AHT20=0x38`、`BMP280=0x77`，改地址见 `main/sensor.h`） |
| 按键 | `GPIO4`（切页 / 长按 5 秒重置配网）、`GPIO5`（语音唤醒 / 关闭对话），均接微动开关到 `GND`（内部上拉） |
| 唤醒指示灯（绿色 LED） | `GPIO47`（高电平点亮，串联限流电阻接 `GND`；唤醒亮、退出灭） |
| 电池与充电检测 | `VBAT_ADC=1`（`ADC1_CH0`，100k/100k 分压）、`PGOOD=13`（USB 接入低有效）、`CHRG=14`（`ETA6002 STAT` 经反相：充电中高、充满低） |

- 避开预留引脚：`GPIO33–37`（Octal PSRAM）、`GPIO19/20`（USB-JTAG）、`GPIO43/44`（外接 UART 日志）。
- 如需调整引脚或切换硬件 AEC，修改 `main/ui/epd.h`、`main/voice/audio.h`（`AUDIO_USE_ES7210_AEC` 置 `1` 启用 ES7210 硬件回采 AEC + 全双工 `realtime` 直接说话打断，ES7210 复用上述 I2C/MCLK/BCLK/WS 并接 `DIN`，`MIC1` 接麦克风、`MIC3` 接功放输出分压回采）、`main/voice/voice.h`（`VOICE_LED_GPIO`）、`main/sensor.h`、`main/button.h` 顶部 `#define`。

## 编译与部署

环境要求：**ESP-IDF v6.0.2**。使用语音功能前，请先按 `xiaozhi-server-rs` 文档在局域网部署服务端并获取 OTA 地址。

```bash
. ~/.espressif/tools/activate_idf_v6.0.2.sh
idf.py build
idf.py -p <串口> flash      # 一并写入 app、分区表、bootloader 与 WakeNet 模型分区
idf.py -p <串口> monitor    # 需交互式终端；也可接 USB-TTL 到 GPIO43/44 查看日志
```

- 首次烧录会自动写入 `model` 分区（`build/srmodels/srmodels.bin`）；若语音模型异常，先执行 `idf.py -p <串口> erase-flash` 再重刷。
- 修改 `sdkconfig.defaults` 后，需删除已有 `sdkconfig` 再重新编译才会生效。

## 配网与设置

1. **首次配网**：上电后连接开放热点 `weather-XXXXXX`（无密码），浏览器打开 `http://192.168.1.1`。
2. **表单设置**：
   - **Wi-Fi**：从扫描列表选择或手动输入 SSID 与密码。
   - **服务信息地址（OTA）**：必填（无默认值），填写局域网服务端地址，如 `http://192.168.1.2:8000/xiaozhi/ota/`（不可填 `localhost`）。
   - **天气城市**：留空按出口 IP 自动定位；填城市名则联网后用 Open-Meteo 搜索并采用首条结果，时钟使用该城市的时区。重名时可试用更精确的地名；查不到时保留并标记上次预报，不改用 IP 定位。屏幕字模不含该地名时显示「天气城市」。
   - **天气与室内提醒**：降水概率、室内高温和高湿阈值均可单独设置，留空关闭。降水看新鲜预报的下三个未来逐时点，温湿度按约 10 分钟一次的板载采样判断；达到阈值时在天气页右下角显示提醒，不播放提示音。
3. **重新配网**：长按切页键 **5 秒**。设备会清除 Wi-Fi 凭据，但保留语音地址和天气设置。修改天气设置也从这里进入，需要重新填写 Wi-Fi 凭据。
4. **调节音量**：默认 `80`（范围 `0–100`），可在语音对话中让助手调整，自动写入 NVS 持久保存。

## 日常使用

- **按键**：`GPIO4` 短按切换「5 天预报 / 未来 10 小时」、长按 5 秒重新配网；`GPIO5` 短按直接唤醒或关闭语音对话。
- **语音问答**：说 **“小鹿小鹿”** 唤醒；播完后约 6 秒内可直接追问，播放中再说唤醒词可打断；说“退下 / 再见 / 拜拜”或静默超时后结束会话并回到待机。
- **语音控制**：可以说“切到逐时预报”“切回五天预报”“切换页面”，也可以问“还剩多少电”“现在在充电吗”。电量是估算值；USB 已接入但未在充电不等同于已充满。
- **自动更新**：联网后按设置的城市（默认按 IP 定位）拉取天气，每 30 分钟更新一次，并通过 SNTP 校时；本地传感器每 10 分钟采样一次（未接入时显示 `--`）。语音助手也支持查询时间、天气、本地温湿度气压、设备状态及调音量。

## 常见排查

| 日志 / 现象 | 排查方式 |
|---|---|
| `voice unavailable` / `WakeNet requires PSRAM` | 检查 ES8311 接线、Octal PSRAM 配置，或 `erase-flash` 后重刷 `model` 分区 |
| `service info URL not configured` | 重进配网页填写服务信息地址（OTA） |
| `server config unavailable` | 检查局域网服务端是否可达、OTA 接口是否返回 WebSocket 配置 |
| 屏幕显示激活码 | 按服务端提示输入激活码完成绑定 |

开发规范与主机回归测试见 [`AGENTS.md`](AGENTS.md)。
