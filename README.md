# Smart Environmental Monitor

**Firmware v1.0.1** · **Seeed Studio XIAO ESP32-C3** · **ESP-IDF 6.1** · **ESP RainMaker Classic**

## 1. Project overview and objectives

The Smart Environmental Monitor (`env_monitor`) is a connected environmental data logger. It measures room temperature and relative humidity, publishes recent readings and historical samples to ESP RainMaker Classic, and raises an audible and mobile alert when the temperature exceeds a user-set threshold.

The project demonstrates event-driven FreeRTOS firmware, cloud telemetry, remote control, recovery after power loss, remote diagnostics, and wireless firmware deployment on a single ESP32-C3.

## 2. Project features

| Feature | Firmware behavior |
| --- | --- |
| DHT11 sampling | Attempts a reading every 5 seconds |
| Live telemetry | Reports temperature and humidity together on a 30-second schedule |
| Historical logging | Submits a time-stamped point for each measurement every 5 minutes |
| Remote fan control | Switches a physical red LED representing the fan |
| Temperature alarm | Drives an active buzzer locally and requests a RainMaker phone notification when online |
| Connectivity | BLE provisioning, automatic Wi-Fi and MQTT reconnection, and a physical Wi-Fi reset |
| Diagnostics and updates | ESP Insights over RainMaker MQTT and single-node HTTPS OTA |
| Google integration | Google Home manual control and Gemini spoken commands submitted with **Send** |

## 3. Hardware components and GPIO connections

The prototype uses a USB-powered XIAO ESP32-C3, a DHT11, a red fan indicator LED, a Wi-Fi status LED, an active buzzer, and the board's BOOT button. The wiring uses a common ground.

| Component | XIAO label | ESP32-C3 GPIO | Connection or behavior |
| --- | --- | --- | --- |
| DHT11 data | D2 / A2 | GPIO4 | Power the sensor from 3V3. Use a 4.7–10 kΩ pull-up from DATA to 3V3 if the sensor board lacks one. |
| Red fan indicator LED | D3 / A3 | GPIO5 | Active high. Connect the LED through a series resistor, such as 220 Ω, to ground. |
| Active buzzer | D4 / SDA | GPIO6 | The firmware drives the alarm output high to activate it. |
| Wi-Fi status LED | D5 / SCL | GPIO7 | Active high with a series resistor. Lights when the station obtains an IP address. |
| Onboard BOOT button | BOOT / D9 | GPIO9 | Active low. The firmware enables the internal pull-up and handles both button edges. |

The **Fan** device controls the red LED in this prototype. No fan motor or relay was part of the verified hardware. The XIAO labels and ESP32-C3 GPIO numbers are separate pin identifiers. [Seeed XIAO ESP32-C3 pinout](https://wiki.seeedstudio.com/XIAO_ESP32C3_Getting_Started/)

## 4. System architecture and data flow

```mermaid
flowchart LR
    DHT["DHT11 on GPIO4"] --> Sensor["Sensor task · 5 s"]
    Sensor -->|"Latest sample"| Cloud["Cloud task"]
    Sensor -->|"Successful samples"| Notify["Threshold task"]
    Cloud -->|"Combined live values · 30 s"| RM["ESP RainMaker Classic"]
    Cloud -->|"Two history points · 5 min"| RM
    Notify -->|"Local alarm command"| Control["GPIO control task"]
    Notify -->|"Cloud alert when MQTT is ready"| RM
    RM -->|"Live values, charts, and push notifications"| App["Original ESP RainMaker app"]
    App -->|"Fan and threshold writes"| RM
    Gemini["Gemini · spoken command + Send"] --> Home["Google Home"]
    Home -->|"Fan power write"| RM
    RM -->|"Parameter write"| Callback["RainMaker write callback"]
    Callback -->|"Fan command"| Control
    Callback -->|"New threshold"| Notify
    Control --> LED["Red fan indicator · GPIO5"]
    Control --> Buzzer["Active buzzer · GPIO6"]
    Diag["ESP Insights diagnostics"] -->|"Shared MQTT transport"| RM
    Dashboard["Classic dashboard"] -->|"OTA job"| RM
    RM -->|"OTA job over MQTT"| OTA["OTA service · HTTPS image download"]
    OTA --> Slot["Inactive application slot"]
```

## 5. Firmware structure and FreeRTOS implementation

[main/app_main.c](main/app_main.c) initializes NVS and GPIO, creates the queues and network event group, initializes the network and RainMaker node, and enables OTA and Insights. It registers the **Env Monitor** node with **Room Sensor** and **Fan** devices, starts the application tasks and sample timer, then starts RainMaker and network provisioning or reconnection.

| Application task | Priority | Role |
| --- | ---: | --- |
| `sensor_task` | 5 | Waits on a task notification from the repeating software timer. Sends successful readings to the alarm queue and overwrites the one-slot cloud queue with the latest reading. |
| `cloud_task` | 4 | Checks live and historical deadlines when a sample arrives. Cloud publishing requires RainMaker to be started and MQTT ready. |
| `notify_task` | 4 | Evaluates the threshold and hysteresis on successful readings. Queues GPIO commands and handles cloud alert cooldown and retry timing. |
| `control_task` | 6 | Receives queued fan and alarm commands and drives their respective GPIO outputs. |
| `net_task` | 5 | Waits on network event bits and handles short-press re-handshake requests. The RainMaker network helper handles Wi-Fi reconnection. |
| `button_task` | 7 | Receives edge timestamps and levels from the GPIO ISR, filters presses shorter than 50 ms, and classifies short and long presses. |

The application creates six FreeRTOS tasks. OTA is a RainMaker SDK service with an application event handler. MQTT connection events set and clear the cloud-ready bit independently of the Wi-Fi status LED.

## 6. Software requirements and dependencies

| Requirement | Verified setup |
| --- | --- |
| Firmware target | ESP32-C3 with 4 MB flash |
| Toolchain | ESP-IDF 6.1 with its Python environment, RISC-V cross-compiler, CMake, and Ninja |
| Cloud SDK | ESP RainMaker SDK v2.3.0, available locally through `RMAKER_PATH` |
| Sensor driver | `esp-idf-lib/dht`, resolved as v1.3.0 in the verified build. The manifest currently allows any version. |
| Phone and cloud | Original **ESP RainMaker** app and RainMaker Classic account. Google Home and Gemini are used for the optional voice path. |
| Serial | USB data connection, 115200 baud. The verified Windows workstation used `COM10`. |

[sdkconfig.defaults](sdkconfig.defaults) sets the target, 4 MB flash size, custom partition table, NimBLE, and Insights MQTT and command-response defaults. ESP-IDF generates the active `sdkconfig`. The verified build used BLE provisioning and Assisted Claiming.

## 7. ESP-IDF build and installation instructions

1. Install the ESP-IDF 6.1 tools and open an ESP-IDF terminal with that environment activated.
2. Obtain the ESP RainMaker SDK v2.3.0 checkout with its submodules initialized. Set `RMAKER_PATH` to the checkout root, which contains `components/` and `examples/common/`.
3. From the project directory, configure and build for ESP32-C3. The commands below show Windows PowerShell with a placeholder SDK path.

```powershell
$env:RMAKER_PATH = 'C:\path\to\esp-rainmaker'
idf.py set-target esp32c3
idf.py build
```

Use `set-target` for a fresh checkout or when changing targets. For an existing ESP32-C3 build, run `idf.py build` to retain its active configuration. If the ESP-IDF environment is already configured but its launcher is unavailable, the verified workstation also built successfully with Ninja against the existing ESP-IDF build directory.

For **initial installation on a new board**, use `idf.py -p COM10 flash monitor`, substituting the detected port. This is a full project flash command that can write the bootloader, partition table, and OTA selection data. Use the OTA workflow below for the commissioned device. The OTA upload artifact is the application binary `build/env_monitor.bin`.

## 8. ESP RainMaker Classic setup and Wi-Fi provisioning

1. Open the original **ESP RainMaker** app and sign in to the intended Classic account.
2. Power the unprovisioned board, enable Bluetooth on the phone, and select **Add Device**. Scan the provisioning QR code shown by the serial monitor or use BLE device discovery.
3. Select a **2.4 GHz Wi-Fi** network and enter its credentials in the app. The firmware uses a random proof of possession for provisioning.
4. Confirm **Env Monitor** appears online with **Room Sensor** and **Fan**. Check that the temperature and humidity values update.

The QR code can include provisioning information. Keep it, Wi-Fi credentials, and node identifiers out of public logs and screenshots.

## 9. Live temperature and humidity monitoring

Open **Env Monitor → Room Sensor** in the original app. Temperature is shown in degrees Celsius and humidity as percent relative humidity. Firmware v1.0.1 uses the physical DHT11 with simulation disabled.

The software timer requests a reading at startup and then every **5 seconds**. Successful values are logged on serial and passed to the cloud and alarm tasks. Failed reads are logged and skipped. The cloud task updates both parameters and requests one combined report on a **30-second** schedule. A report waits for the next valid sample when the deadline falls between readings. Live values depend on Wi-Fi and MQTT readiness.

## 10. Historical environmental data logging

Temperature and humidity use RainMaker **Simple Time-Series**. Approximately every **5 minutes**, the firmware submits one point per parameter using `esp_rmaker_param_report_simple_ts_data()`. Both points use the same synchronized epoch timestamp. Each point is submitted separately from the live report. Following an outage, the firmware uses a fresh sample without replaying missed intervals.

In the original ESP RainMaker app, open the history for each **Room Sensor** parameter and select the **line chart**. Both charts and fresh post-OTA history were verified. A serial `History publish accepted` message indicates MQTT client acceptance. The app history provides separate evidence of cloud storage.

The SDK can submit the initial configured values of **25 °C and 50% RH** during node initialization. Treat those as startup defaults when interpreting the charts. [Espressif Simple Time-Series guide](https://docs.rainmaker.espressif.com/docs/dev/firmware/firmware-faq/params-attrs-ts-phone-app/how-do-i-implement-time-series-data-logging/)

## 11. Remote fan LED control

In RainMaker, toggle **Fan** ON and OFF. The standard Fan power parameter reaches the firmware write callback, which queues a GPIO command and reports the new parameter value. GPIO5 drives the red LED. The same callback handles Google Home commands. The fan indicator can be controlled while the separate buzzer output is active.

## 12. Temperature threshold, buzzer and push notifications

The **Threshold** slider runs from **20 to 60 °C** in 1 °C steps, with a default of **35 °C**. On a successful sample, the local buzzer activates when temperature is strictly above the threshold. An active alarm clears only when temperature is strictly below **threshold minus 1 °C**. Local evaluation continues when the node is offline.

With MQTT ready, the firmware calls `esp_rmaker_raise_alert()` and logs the result. API acceptance starts a **60-second cooldown**. A failed submission waits at least **15 seconds** before retrying on a later qualifying sample. Sustained high temperature can generate another notification after the cooldown. Phone receipt is verified separately from the firmware's acceptance log.

To test, allow phone notifications for ESP RainMaker, note the current threshold, and lower it below the measured temperature. Verify the buzzer and wait for the phone warning. Restore the original threshold and confirm the reading is below its hysteresis boundary so the buzzer clears.

## 13. Physical Wi-Fi reset and automatic power-loss recovery

- **Power-loss recovery:** With the board provisioned, remove and restore USB power. The board uses the saved Wi-Fi settings to reconnect and re-establish MQTT automatically. This was physically verified.
- **Short press while running:** Press and release BOOT for at least 50 ms and less than 3 seconds. The firmware requests a Wi-Fi disconnect so the network helper can reconnect using the saved configuration.
- **Long press while running:** Hold BOOT for at least 3 seconds and release to request a Wi-Fi reset. Re-provision using the original app. This workflow was verified along with sensor readings and fan LED control after re-provisioning.

GPIO9 is also a boot strapping pin. Perform the application button tests after the board has booted.

## 14. ESP Insights diagnostics

Insights initializes after the RainMaker node is created and uses the existing RainMaker MQTT transport. The active build collects heap and Wi-Fi metrics and network variables. Heap and Wi-Fi metrics are polled every **30 seconds**, and periodic Insights reporting is configured for **60–240 seconds**. Insights and RainMaker command-response are enabled. Application log capture is configured for error-level messages.

Sign in to the public Classic dashboard using the account that claimed the node and has administrator access. Under **Nodes**, open the existing node and select **Insights**. Choose a recent time range and verify fresh heap and RSSI readings. The dashboard also received diagnostic events and network variables during verification. [RainMaker Classic dashboard](https://dashboard.rainmaker.espressif.com/) · [Espressif Insights guide](https://docs.rainmaker.espressif.com/docs/product_overview/integrated_solutions/esp-insights/)

## 15. OTA firmware update

The project version is set by `PROJECT_VER` in [CMakeLists.txt](CMakeLists.txt). RainMaker sends the job over MQTT, and the node downloads the application image over HTTPS. ESP-IDF validates the image, writes the inactive application slot, and updates the OTA boot selection. This preserves the bootloader, partition table, provisioning data, and RainMaker identity during normal OTA operation.

| Slot | Offset | Capacity |
| --- | --- | ---: |
| `ota_0` | `0x20000` | 1,769,472 bytes |
| `ota_1` | `0x1D0000` | 1,769,472 bytes |

1. Keep a hash-verified recovery copy of the current application. Build the new version for the same `env_monitor` project and confirm the application fits in either slot.
2. With node administrator access, open **Firmware Images → Add Image** in the Classic dashboard. Upload `build/env_monitor.bin` with **Upload raw** unchecked and confirm the extracted model and version.
3. Start passive serial monitoring. Select the image, then choose **Actions → Start OTA**. Select only the intended node and use **Force Push** for an immediate demonstration. Keep the USB power supply connected.
4. Verify the HTTPS installation, automatic reboot, slot address, new firmware version and ELF hash in serial. Check Wi-Fi and MQTT reconnection, refresh the dashboard, and exercise the application features.

The verified v1.0.1 image is **1,721,632 bytes**, leaving **47,840 bytes (2.70%)** per slot. Automatic application rollback is disabled. If an update fails before activation, inspect the job status and serial errors before retrying. If a selected image fails to run, the recovery plan is to verify the boot selection and restore the known-good application to the selected slot via USB, preserving the other flash regions. [Firmware upload guide](https://docs.rainmaker.espressif.com/docs/dev/dashboard-cli/dashboard-user-guide-firmware-images/) · [OTA job guide](https://docs.rainmaker.espressif.com/docs/dev/dashboard-cli/dashboard-user-guide-ota/)

## 16. Google Home and Gemini voice control

1. In Google Home, open **Works with Google**, search for **ESP RainMaker**, and link the Classic account that owns the node.
2. Open **Fan** in Google Home and test the manual toggle. Watch the physical red LED turn on and off.
3. In Gemini, speak “Turn on the fan” and tap **Send**. Then speak “Turn off the fan” and tap **Send** again. In the verified workflow, Gemini routed both actions through Google Home and RainMaker to the same LED.

The demonstration used spoken input with manual submission. [Espressif voice integration guide](https://docs.rainmaker.espressif.com/docs/dev/firmware/fw_usage_guides/voice-assistant-usage/) · [Google Home account linking](https://support.google.com/googlehome/answer/9159862)

## 17. Experimental results and functional verification

| Test | Verified result |
| --- | --- |
| DHT11 sampling | **5-second** timer interval. Successful readings were observed on serial and in the app. |
| Combined live cloud telemetry | **30-second** schedule. The history-build capture recorded 32 combined reports, with 29 gaps of 30 seconds and two gaps of 35 seconds. |
| Historical logging | **5-minute** schedule. A 16-minute capture showed three accepted pairs with matching timestamps within each pair and exactly 300 seconds between pairs. |
| Wireless OTA | Successful HTTPS update from **v1.0.0 to v1.0.1**. Dashboard reported **Finished**, **100%**, **1 successful node**, **0 failed nodes**. |
| Post-OTA boot | Automatically booted **`ota_1` at `0x1D0000`**. The firmware version and ELF hash matched the approved build. |
| Post-OTA reconnection | **Wi-Fi 4.500 s** and **MQTT 7.013 s** after boot, from serial timestamps. |
| Post-OTA app history | Fresh temperature and humidity history verified at **14:50 on 9 December 2026 (MYT)**. Both historical line charts were available in the original app. |
| ESP Insights memory | Free heap **90,252 bytes**, largest free block **81,920 bytes**, and minimum free heap **75,420 bytes**. |
| ESP Insights Wi-Fi | Recent RSSI approximately **−50 to −70 dBm**. |
| Google Home | Manual Fan control drove the physical red LED. |
| Gemini | Spoken **ON** and **OFF** commands drove the physical red LED through Google Home after manual submission with **Send**. |
| Recovery | Physical USB power removal/restoration and BOOT-button Wi-Fi reset followed by BLE re-provisioning were verified. |
| Post-OTA regression | All core functions continued working after OTA. Live sensor readings, remote fan LED, threshold buzzer, phone push notifications, and fresh history were checked. |

The Insights figures are dashboard observations. The history capture verifies MQTT client acceptance for specific timestamped pairs. The app check verifies fresh cloud history and chart availability without a point-by-point reconciliation to the serial timestamps and values.

## 18. Challenges, solutions and known limitations

| Observation | Resolution or limitation |
| --- | --- |
| RainMaker Classic firmware provisioned through ESP RainMaker Home to the Neo backend repeatedly lost MQTT with EOF errors. | Provisioning through the original ESP RainMaker app on Classic restored stable connectivity. |
| The DHT11 returned recurring phase B timeouts. | Continuity testing identified a suspected faulty jumper. Correcting its connection restored successful readings and eliminated observed timeout errors in the follow-up capture. |
| Frequent temperature and humidity updates exhausted the shared MQTT publish budget and coincided with missing phone alerts. | Kept five-second sampling, batched current values at 30 seconds, and moved history to five minutes. Routine sensor traffic is about **2.4 publishes/minute** against **12 credits/minute** replenished, before alerts, Insights, and other RainMaker traffic. Alert result logging and retry handling now distinguish accepted submissions from failures. |
| Insights reported an `ESP_ERR_INVALID_STATE` warning during default event-loop creation. | The network helper had already created the loop. The Insights helper explicitly continues in this case, and diagnostic reception was verified. |
| Insights recorded an earlier **1,700-byte allocation failure**. | The exact cause was not established. Later dashboard readings showed stable memory, including the heap and largest-block values above. |
| OTA image capacity is limited. | Both slots fit v1.0.1 with **47,840 bytes** free each. Recovery uses the saved application image if needed because automatic app rollback is disabled. |
| Historical upload depends on time sync, valid samples, and MQTT readiness. | Missed history intervals are skipped. The firmware has no offline history backfill. |

## 19. Repository structure

| Path | Purpose |
| --- | --- |
| [`CMakeLists.txt`](CMakeLists.txt) | Top-level ESP-IDF project, RainMaker component paths, and firmware version |
| [`main/app_main.c`](main/app_main.c) | GPIO, FreeRTOS tasks, RainMaker devices, telemetry, alerts, and service setup |
| [`main/CMakeLists.txt`](main/CMakeLists.txt) | Main component build registration |
| [`main/idf_component.yml`](main/idf_component.yml) | Managed DHT driver dependency |
| [`sdkconfig.defaults`](sdkconfig.defaults) | Tracked firmware configuration defaults |
| [`partitions.csv`](partitions.csv) | NVS, OTA metadata and slots, factory storage, and core-dump partition |
| [`docs/index.html`](docs/index.html) | Separate web report template |
| `.clangd`, `.vscode/settings.json` | Editor and local development settings |
| `build/`, `managed_components/`, `sdkconfig`, `dependencies.lock` | Generated local build files and dependency state, excluded from Git |
