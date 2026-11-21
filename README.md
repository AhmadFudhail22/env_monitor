# EGB 4143 Project - Smart Environmental Monitor (ESP32-C3)

Easiest project that satisfies every mandatory requirement: DHT11 temperature/humidity monitor + fan + buzzer + push alert + voice + OTA + Insights. No water or external materials needed.

Deadline: Sat 5 Dec 2026, 23:59 (MYT). Today is 21 Nov, so you have 14 days.

---------------------------------------------------------------
## 1. Why this project
- Needs only: ESP32-C3, DHT11, 1 LED (fan), 1 LED (Wi-Fi), buzzer, push button (BOOT button works).
- Covers all rubric items: sensor, cloud, RTOS tasks, push notification, voice, OTA, Insights, reset button.
- Matches theme "Smart Environmental Data Logger" from the brief.
- No DHT11? Keep `SIMULATE_SENSOR 1` in app_main.c. Everything still works (fake rising/falling temperature). Wire a real sensor later. Say clearly in the report if you used simulation.
- If you only have an analog sensor like MCP9700, tell me and I'll swap the driver.

---------------------------------------------------------------
## 2. Flow (how it works)

1. Boot -> NVS, Insights, GPIO, queues, RainMaker node and 2 devices (Room Sensor, Fan).
2. Wi-Fi provisioning through RainMaker app (BLE). Credentials stored; reboot or power loss reconnects automatically.
3. Software timer (5 s) wakes **sensor_task** -> reads DHT11 -> posts to 2 queues.
4. **cloud_task** updates Temperature/Humidity in RainMaker -> visible in app and Insights.
5. **notify_task** compares with Threshold (slider in app). Over threshold -> buzzer ON locally + `esp_rmaker_raise_alert()` push notification (60 s cooldown).
6. App toggle or voice command ("turn on the fan") -> RainMaker write callback -> **control_task** -> GPIO.
7. **net_task** handles Wi-Fi loss with event group + back-off. **button_task**: short press = re-handshake, hold 3 s = erase Wi-Fi.
8. OTA: upload new firmware to RainMaker -> device downloads and reboots.

---------------------------------------------------------------
## 3. Wiring

| Part | ESP32-C3 pin |
|---|---|
| DHT11 DATA | GPIO4 (VCC 3.3V, GND; 10k pull-up if bare 3-pin-less sensor) |
| Fan (LED + 220R, or relay IN) | GPIO5 |
| Active buzzer (+) | GPIO6 |
| Wi-Fi LED + 220R | GPIO7 |
| Button | GPIO9 (BOOT button on most devkits) to GND |

If your board differs, change the `PIN_*` defines in `main/app_main.c`. Avoid GPIO2, 8, 9 for other things (strapping), GPIO18/19 are USB.

---------------------------------------------------------------
## 4. Software setup (one time)

1. Install ESP-IDF (use the version recommended in the esp-rainmaker README, check it first; v5.x series).
2. Clone RainMaker:
   ```
   git clone --recursive https://github.com/espressif/esp-rainmaker.git
   export RMAKER_PATH=$PWD/esp-rainmaker
   ```
3. Install the **ESP RainMaker** phone app (Android/iOS), create an account.
4. Copy this `env_monitor` folder, then:
   ```
   . $IDF_PATH/export.sh
   cd env_monitor
   idf.py set-target esp32c3
   idf.py menuconfig      # search "insights" and make sure ESP Insights + RainMaker integration is enabled
   idf.py build flash monitor
   ```
5. In the app: Add device -> scan the QR in the serial monitor (or choose BLE) -> pick your Wi-Fi (2.4 GHz only) -> done.
6. If the build complains about an API name, compare with `esp-rainmaker/examples/switch` and `examples/temperature_sensor`; names change slightly between versions.

---------------------------------------------------------------
## 5. Feature-by-feature checklist

### A. RainMaker monitoring and control
- App shows Room Sensor (Temperature, Humidity, Threshold) and Fan toggle.
- Toggle Fan -> LED on GPIO5 lights.

### B. Push notification
- In app: Settings -> Notifications -> enable.
- Drag Threshold below current temperature (or let simulation rise above it) -> phone gets "Warning! High Temperature Detected: xx°C".
- Optional extra: app Automations (Temperature > X -> Fan on).

### C. Voice assistant
Alexa: Alexa app -> Skills -> search "ESP RainMaker" -> enable -> sign in with RainMaker account -> discover devices.
Google: Google Home app -> + -> Set up device -> Works with Google -> "ESP RainMaker" -> sign in.
Say: "Alexa, turn on the fan" / "Hey Google, turn on the fan".
Temperature query ("what's the temperature") works on Alexa for some sensor setups; Google support is limited. Use the fan command for the demo, and show the query only if it works for you.
You can use the Alexa/Google app on your phone as the "speaker" for the video.

### D. OTA
1. Flash v1.0.0 (`PROJECT_VER` in top CMakeLists.txt).
2. Make a visible change (e.g. `DEFAULT_THRESHOLD_C` 35 -> 30, or an extra log line), set `PROJECT_VER "1.1.0"`, `idf.py build`.
3. Upload `build/env_monitor.bin` in RainMaker: either the CLI (`esp-rainmaker/cli`: `pip install -r requirements.txt`, `rainmaker.py login`, `rainmaker.py otaupgrade --nodeid <id> build/env_monitor.bin`) or the web dashboard OTA section (check current UI).
4. Device downloads, reboots, serial log shows 1.1.0. Record this for the video.

### E. Espressif Insights
- Open the Insights dashboard (dashboard.insights.espressif.com) and sign in with the RainMaker account used for the device. Should list your node: uptime, heap, RSSI, reboots, logs. Screenshot it.
- If the node does not show up, recheck menuconfig Insights options and that Insights is enabled in your RainMaker account.

### F. Recovery + button (mandatory note in brief)
- Unplug power, plug back: device must reconnect and show Online without touching anything (record this).
- Turn router off, wait, turn on: `net_task` retries, LED GPIO7 comes back.
- Short press button: re-handshake. Long press 3 s: reset Wi-Fi, reprovision.

---------------------------------------------------------------
## 6. 14-day plan

| Days | Task |
|---|---|
| 21-22 Nov | Install IDF + RainMaker, build/flash this code in simulation mode, provision, see app |
| 23-24 | Wire hardware, set `SIMULATE_SENSOR 0`, verify real readings |
| 25-26 | Notifications + voice linking |
| 27-28 | OTA test + Insights |
| 29 Nov-1 Dec | Recovery tests, tidy code, GitHub commits (commit every step!) |
| 2-3 Dec | Photos, screenshots, schematic (Wokwi/Fritzing), fill in docs/index.html, record video |
| 4 Dec | Publish report, make submission PDF, test all links |
| 5 Dec | Buffer; submit before 23:59 |

---------------------------------------------------------------
## 7. Deliverables

### GitHub (15%)
- `git init`, add `README.md` (copy sections 1-5 here, plus photos), commit **often** with meaningful messages ("add DHT11 task", "add OTA", ...). Single big commit loses marks.
- Push to a public repo.

### Web report (15%)
- `docs/index.html` is a ready template. Put images in `docs/images/` (schematic.png, prototype.jpg, app_home.png, notification.png, voice.png, ota.png, insights.png).
- Replace the orange TODO items, name/ID, GitHub link, YouTube ID.
- GitHub repo -> Settings -> Pages -> Deploy from branch `main`, folder `/docs`. Link: `https://USERNAME.github.io/REPO/`.

### Video (15%), 3-5 min
Show: hardware -> app live data -> change threshold -> notification -> voice fan on/off -> unplug/replug recovery -> button -> OTA update -> Insights -> quick code walkthrough of tasks. Upload to YouTube (unlisted OK), embed in the report and keep a separate link.

### Submission PDF (single page)
```
Project Submission - Smart Environmental Monitor
Submission Date: DD/12/2026
Student: Name and ID

GitHub Code and Documentation
GitHub Repository Link: https://github.com/...
Description: ESP-IDF firmware, 7 FreeRTOS tasks, README, wiring, ...

Web-Based Project Report
Report Link: https://USERNAME.github.io/REPO/
Description: Hardware design, firmware, RTOS, cloud, notification, voice, OTA, Insights, results.

Video Demonstration
Video Link: https://youtu.be/...
Description: X min demo of ...
```
Export as PDF, test all links in a private window, upload to ULEARN (only one document).

---------------------------------------------------------------
## 8. What is optional vs mandatory

Mandatory (cover all, marks tied to them):
ESP32-C3 + ESP-IDF (no Arduino), FreeRTOS with no blocking delays, RainMaker app monitoring and control, Insights, push notifications, Alexa or Google (only one needed), OTA, auto Wi-Fi recovery, physical reset/re-handshake button, GitHub, web report with schematic + block diagram, video embedded + separate link.

Optional:
- Bonus challenge: custom mobile app instead of RainMaker app (MQTT + REST). Skip it.
- OLED/LCD, keypad, extra sensors (brief says "some of" the components). Add an OLED only if time remains.
- Both Alexa AND Google (one is enough).
- Second sensor (MQ-135, soil) or extra automations/schedules in the RainMaker app.
- Task names don't have to match the sample table exactly ("wherever possible").
- Creativity marks (10%): a small extra like auto-fan at threshold, or local buzzer working offline (already included) helps.

---------------------------------------------------------------
## 9. Common problems
- Provisioning fails: use 2.4 GHz Wi-Fi, phone Bluetooth + location on.
- No push notification: enable notifications in app, device must be online, cooldown 60 s.
- Voice cannot find device: re-link skill, rename devices simply ("Fan").
- DHT11 read failed: check 3.3V, pull-up, GPIO4, wait 1 s after power.
- Insights missing: re-check menuconfig Insights options.
