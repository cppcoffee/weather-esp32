# weather-esp32

English | [简体中文](README.zh-CN.md)

A weather and AI voice panel built with an ESP32-S3 and a 2.9-inch e-paper display (SSD1680, 296×128), using ESP-IDF and C. It shows a five-day forecast and a ten-hour hourly forecast starting with the current hour. It also supports SNTP timekeeping, local temperature, humidity and pressure monitoring, browser-based Wi-Fi setup, and on-device wake-word detection with WakeNet.

The companion self-hosted voice server is [`xiaozhi-server-rs`](https://github.com/cppcoffee/xiaozhi-server-rs).

## Hardware and wiring

The pin assignments below match the `weather-esp32-v5` schematic. The controller is an **ESP32-S3-WROOM-1-N16R8** with 16 MB of flash and 8 MB of Octal PSRAM.

| Module | Wiring and configuration |
|---|---|
| E-paper display (SSD1680, FPC2) | 24-pin connector, single chip select. SPI `SCK=7`, `MOSI=6`, `RST=17`, `DC=16`, `CS1=15`, `BUSY=18`; `3.3 V` supply |
| Audio (ES8311 + NS4150B) | I²S `BCLK=41`, `MCLK=42`, `WS=39`; `DOUT=38` connects to ES8311 `DSDIN`, and `DIN=40` connects to `ASDOUT`. Control I²C: `SCL=11`, `SDA=12`; ES8311 address `0x18`. `PA_EN=8` is active high |
| Onboard sensors (AHT20 + BMP280) | I²C `SDA=4`, `SCL=5`; `3.3 V` supply. AHT20 address `0x38`. BMP280 `SDO` is tied high for address `0x77` |
| Buttons | `GPIO21` to SW1 (change page; hold for 5 seconds to reconfigure Wi-Fi), `GPIO48` to SW4 (wake or end voice chat). Both buttons pull to ground when pressed and use internal pull-ups |
| Wake indicator (blue LED2) | `GPIO47` drives a standard blue LED through `R55` (1 kΩ); active high |
| Battery and charge sensing | `VBAT_ADC=1` (`ADC1_CH0`, 100 kΩ / 100 kΩ divider); `PGOOD=13` is low when USB is connected; `CHRG=14` is the inverted ETA6002 `STAT` signal (high while charging, low when full) |
| Charge indicator (bicolor LED1) | HSMF-C157 powered by USB 5 V. Steady orange while charging, steady green when full, alternating orange and green when no battery is installed or charging times out, and off when USB is unplugged. It also indicates charging with SW3 off |
| USB-C (J3) | `D−=19`, `D+=20`; used for USB Serial/JTAG flashing and logs |

- FPC2 pin 12 is CS1 (`EPD_CS` on the schematic); pin 1 (CS2) is unused. Pin 3 (RESE) is connected to ground through R1, a fixed 0.47 Ω resistor.
- `GPIO33–37` are reserved for Octal PSRAM. The top-side test pads below U1 expose GPIO9 and GPIO10. The right-side pads, from top to bottom, are GPIO2, UART0 TX (GPIO43), and UART0 RX (GPIO44). UART uses 3.3 V logic; TX and RX are named from the panel's perspective.
- The prototype uses a protected single-cell lithium-polymer pouch battery rated at 3.7 V and 2000 mAh. Connect the protection board's positive output (P+) to BAT1 pin 1 and negative output (P−) to pin 2. BAT1 is a two-pin PH2.0 connector; cell temperature is not measured.
- The ETA6002 terminates charging at 4.2 V. R12 (2 kΩ) sets the fast-charge current to about 500 mA. Verify that the battery pack is rated to charge at 500 mA up to 4.2 V.
- SW3 controls Q7 (AO3401A) to switch the main board's power independently of the charging circuit. If you unplug USB while the board is running, the battery can continue powering it through the ETA6002 `SYS` output.
- V5 uses the ES8311 for capture and playback and keeps `AUDIO_USE_ES7210_AEC=0`. ES7210-based hardware variants can set it to `1` in [`audio.h`](main/voice/audio.h) to enable hardware echo-reference capture and full-duplex `realtime` mode. The ES7210 shares the audio I²C, MCLK, BCLK and WS lines. Connect its data output to the controller's `DIN`, the microphone to `MIC1`, and an attenuated amplifier output to `MIC3` as the echo reference.

## Build and deploy

Install **ESP-IDF v6.0.2**. Before using voice features, follow the `xiaozhi-server-rs` documentation to deploy the server on your local network and obtain its OTA URL.

Connect the board's USB-C port with a USB data cable. Replace `PORT` below with the USB Serial/JTAG port detected by your system.

```bash
. ~/.espressif/tools/activate_idf_v6.0.2.sh
idf.py build
idf.py -p PORT flash
idf.py -p PORT monitor
```

- `idf.py flash` also writes the `model` partition (`build/srmodels/srmodels.bin`). If the voice model does not load, first make sure you flashed the full image.
- Changes to `sdkconfig.defaults` do not automatically update an existing `sdkconfig`. Use `idf.py menuconfig`, or back up and move `sdkconfig` out of the way before rebuilding so that ESP-IDF generates a new config from the defaults.

## Wi-Fi setup and settings

1. **First-time setup:** Power on the device, join the open `weather-XXXXXX` access point, and open `http://192.168.1.1` in a browser.
2. **Fill in the form:**
   - **Wi-Fi:** Choose a network from the scan results or enter the SSID and password manually.
   - **Service information URL (OTA):** Required; there is no default. Enter the server's LAN URL, for example `http://192.168.1.2:8000/xiaozhi/ota/`. Do not use `localhost`.
   - **Weather city:** Leave blank for location by public IP. If you specify a city, Open-Meteo uses the first search result and the clock uses that city's time zone. Try a more specific place name if several places share a name. If the city cannot be found, the previous forecast is kept and marked as stale; the device does not fall back to IP geolocation. If the display font lacks the characters for the city name, it shows `天气城市` (weather city).
   - **Weather and indoor alerts:** Set separate thresholds for rain probability, high indoor temperature and high indoor humidity. Leave a field blank to disable it. Rain alerts use the next three future hourly entries from a fresh forecast. Indoor alerts use the latest onboard sensor sample. When a threshold is met, the weather page shows an alert in the lower-right corner without playing a sound.
3. **Reconfigure:** Hold SW1 for **5 seconds**. The device clears Wi-Fi credentials but keeps the voice server URL and weather settings. Use the same portal to change weather settings; you will need to re-enter the Wi-Fi credentials.
4. **Volume:** Defaults to `80` on a scale of `0–100`. Ask the voice assistant to adjust it; the new setting is saved in NVS.

## Day-to-day use

- **Buttons:** Press SW1 to switch between the five-day and hourly forecasts. Press SW4 to start or end a voice conversation.
- **Hands-free wake:** The wake word is **“小鹿小鹿”** (*Xiǎolù xiǎolù*), even when you speak English. Say it during playback to interrupt. After a reply ends, you have about 15 seconds to ask a follow-up. To end the conversation, press SW4, say “再见” (*zàijiàn*, goodbye), or wait for it to time out. English “goodbye” is not a built-in exit command.
- **Speaking English:** The default Doubao ASR can transcribe both English and Mandarin without changing the ASR settings. For English replies, add `Reply in the same language as the user.` to the server's `[llm].prompt` and use a TTS voice that supports English. Some built-in replies are still in Chinese.
- **Voice controls:** Ask “What's the weather today?”. To check the battery, try “How much battery is left?” or “Is it charging right now?” Battery level is an estimate; being connected to USB without charging does not necessarily mean the battery is full.
- **Music (AI tools only):** Update `xiaozhi-server-rs` first, then the firmware. Put MP3, WAV or FLAC files in the server's `[music].dir`. Try “What songs are in the library?”, “Play a random song”, or “Play Moonlight” if your library contains a track named `Moonlight`. The server's `music_search` tool searches or picks a random track, and the device's `self.audio_speaker.play_music` tool plays the selected `id`. “Play some music” or “Play the next track” plays one track in library order. Playback starts after the voice reply. If you change the selection in the same turn, only the last successfully scheduled track plays. Use the wake word to interrupt; tracks do not play continuously, and there is no dedicated music button gesture.
- **Internet radio (AI tools only):** Install FFmpeg on the server and configure station names and live stream URLs in `[music.stations]`. Try “What radio stations are available?”, “Play a random radio station”, or “Play News Radio” if you configured a station named `News Radio`. Radio streams continuously until stopped; say the wake word to interrupt it.
- **Wi-Fi signal:** The Wi-Fi icon in the top-right corner of the forecast pages, just left of the battery, has three strength levels. A cross means the device is offline or could not read signal strength. The device samples after obtaining an IP address and then at the configured interval while connected. It does not sample while offline and redraws the icon only when its state changes.
- **Automatic updates:** Once online, the device fetches weather for the configured city (public-IP location by default) and synchronizes its clock with SNTP. Missing local sensor readings display as `--`. You can ask the assistant about the time, weather, local temperature, humidity, pressure, and device status, or ask it to adjust the volume.

### Polling interval

Weather updates, indoor sensor readings, on-screen Wi-Fi signal sampling, and battery voltage sampling share one interval. The default is 30 minutes, and the range is 5 minutes to 6 hours. Existing devices use their saved weather interval.

Say “Update the weather every 15 minutes” to adjust the shared interval. The assistant calls `self.device.set_poll_interval` (for example, `{"source":"weather","seconds":900}`) and can read the value for all four sources in `poll_intervals_seconds` from `self.get_device_status`. Successfully saved settings take effect without a reboot and survive restarts.

Failed weather requests still use the normal retry backoff. Wi-Fi signal is sampled after reconnecting, and USB or charging state changes trigger an extra battery reading. Asking the assistant for Wi-Fi signal strength is not subject to the display polling interval.

### Overnight deep sleep

Once the device has synchronized its clock and learned the forecast location's time zone, it enters deep sleep from 00:00 to 04:00 local time. Wi-Fi and data collection pause, and the e-paper keeps its last image. The RTC timer wakes the device around 04:00 to reconnect and refresh. Press the page button (GPIO21) to resume normal operation for five minutes before returning to sleep if it is still before 04:00. A cold boot may connect first to learn the time and time zone.

## Troubleshooting

| Log or symptom | What to check |
|---|---|
| `voice unavailable` / `WakeNet requires PSRAM` | Check ES8311 wiring and the Octal PSRAM configuration, then use `idf.py flash` to write the full image including the `model` partition |
| `service info URL not configured` | Reopen the setup portal and fill in the service information URL (OTA) |
| `server config unavailable` | Verify that the LAN server is reachable and its OTA endpoint returns the WebSocket configuration |
| An activation code appears on screen | Follow the server's instructions to enter the code and pair the device |

AI-callable device tools are registered in [`main/mcp/device_mcp.c`](main/mcp/device_mcp.c) and grouped by function in `main/mcp/tool_*.c`. The tools share the [`main/mcp/device_snapshot.c`](main/mcp/device_snapshot.c) data snapshot. The Xiaozhi protocol adapter lives in [`components/esp_xiaozhi/`](components/esp_xiaozhi/).

See [`AGENTS.md`](AGENTS.md) for development conventions and validation requirements.
