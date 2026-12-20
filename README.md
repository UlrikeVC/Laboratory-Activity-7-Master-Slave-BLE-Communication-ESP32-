# Laboratory Activity 7: Master–Slave BLE Communication (ESP32)

## Hardware/roles

- ESP32-S3: **Master**, push button between GPIO4 and GND. The internal GPIO pull-up is enabled.
- ESP32 DevKit #1: **Slave 1** (`BLE_SLAVE_1`), GPIO2 -> 220–330 Ω resistor -> LED **anode (+, long leg)**; LED **cathode (-, short leg)** -> GND.
- ESP32 DevKit #2: **Slave 2** (`BLE_SLAVE_2`), same LED circuit.
- Power each board by its own USB cable. BLE is wireless: **no shared wiring between the three boards is required**.
- Use an external LED/resistor; onboard LEDs are not necessarily GPIO2, and GPIO2 is a boot strapping pin on some ESP32 DevKit boards. If upload/boot problems arise, disconnect external LED during flashing or change LED_GPIO in both slave codes to a free output-capable GPIO such as 18 (and rewire accordingly).

## Projects (each folder is opened as a separate PlatformIO project)

| Folder | Board | Source |
|---|---|---|
| `00_address_check` | S3 (`-e esp32s3`) or DevKit (`-e esp32dev`) | `src/main.c` |
| `01_master_esp32s3` | ESP32-S3 | `src/main.c` |
| `02_slave1_esp32dev` | ESP32 DevKit #1 | `src/main.c` |
| `03_slave2_esp32dev` | ESP32 DevKit #2 | `src/main.c` |

PlatformIO configuration: Espressif32 platform 6.4.0 / ESP-IDF, NimBLE enabled by `sdkconfig.defaults`. No third-party Arduino libraries are required. If you have a different S3 board than the common ESP32-S3-DevKitC-1, update the PlatformIO `board` ID to its actual model.

## Assignment procedure

1. Connect **one board at a time** to the computer. Open `00_address_check` in VS Code. Upload the S3 environment for the S3 board, then the `esp32dev` environment on each DevKit. Open the serial monitor at **115200 baud** and record the printed BLE MAC addresses of all three boards. Record the COM port for each.
2. UUIDs already generated in source (all three projects share the same UUIDs; leave them equal):
   - Service `6f0a1234-2345-4567-89ab-cdef01234567`
   - Characteristic `6f0a1235-2345-4567-89ab-cdef01234567`
   - For the lab, you may generate and replace them with your own UUID pair, but change all three source files to match.
3. First test one slave: upload `02_slave1_esp32dev`, then upload `01_master_esp32s3`. Power both; watch logs. Master should show `BLE_SLAVE_1 READY`; one LED responds to the master push button.
4. Upload `03_slave2_esp32dev` onto the second DevKit, power all boards, and look for `BLE_SLAVE_1 READY` and `BLE_SLAVE_2 READY`. Press the push button; **both LEDs toggle ON together / OFF together**. Newly connected slaves synchronize to current state. If a slave disconnects it advertises again, and the master attempts to reconnect.
5. Save real serial screenshots for **all three boards**, photos of both physical LED circuits, and a short video proving both slave LEDs respond. Do not claim testing before you perform it.
6. Replace the placeholders below with actual group/student info. Put real screenshots in `evidence/` and link the demo video here (or store it in repository if small).
7. Push repository to GitHub. Each individual group member submits the **same GitHub repository URL**, as required by the lab.

## Sample PlatformIO commands (PowerShell)

```powershell
# From each project folder:
pio run
pio run -t upload --upload-port COM3
pio device monitor -p COM3 -b 115200

# Address check: choose environment
pio run -e esp32s3 -t upload --upload-port COM3
pio run -e esp32dev -t upload --upload-port COM4
```

Replace COM3/COM4 with your actual serial port. Close the serial monitor before uploading if the COM port is occupied. On some S3 boards the serial console uses the USB-UART port; verify USB cable, port, and board model.

## What to capture as evidence

- [ ] Three BLE MAC addresses recorded (see below)
- [ ] Master serial output: two slave names + READY + ON/OFF commands
- [ ] Slave 1 serial output: advertise / connect / received command / LED status
- [ ] Slave 2 serial output: advertise / connect / received command / LED status
- [ ] Master physical push button and each slave LED with resistor
- [ ] Short demo video showing master push button controlling both LEDs
- [ ] Group role descriptions and repository link

## Group README fields to complete

- Group name: **[FILL IN]**
- Master (ESP32-S3): **[student name]** — [work done]
- Slave 1 (ESP32 DevKit): **[student name]** — [work done]
- Slave 2 (ESP32 DevKit): **[student name]** — [work done]
- Master BLE MAC: **[FILL IN]**
- Slave 1 BLE MAC: **[FILL IN]**
- Slave 2 BLE MAC: **[FILL IN]**
- Demo video: **[link to video after recording]**

## Troubleshooting

- If no slaves discovered, check names `BLE_SLAVE_1` / `BLE_SLAVE_2`, all three power connections, 115200 monitors, and that both slave programs were flashed onto DIFFERENT boards. BLE does not require Wi-Fi.
- If only one slave connects, check S3 master project's `sdkconfig.defaults` contains `CONFIG_BT_NIMBLE_MAX_CONNECTIONS=3`. Run `pio run -t clean` and rebuild if you changed SDK config.
- If LED does not light: check anode/cathode polarity, ground, 220–330 Ω resistor and GPIO2 wiring. On-board LED wiring varies between boards.
- If monitor is blank on an ESP32-S3, check the board model/USB serial mode, correct COM port, and reset once.
- If the master sends a command before a slave reaches READY, it reports the button state and synchronizes when the slave is ready; the other connected slave still responds.

### References
- [Espressif NimBLE central example (ESP-IDF 5.1.1)](https://github.com/espressif/esp-idf/tree/v5.1.1/examples/bluetooth/nimble/blecent)
- [Espressif NimBLE peripheral example (ESP-IDF 5.1.1)](https://github.com/espressif/esp-idf/tree/v5.1.1/examples/bluetooth/nimble/bleprph)
- [PlatformIO ESP-IDF project structure](https://docs.platformio.org/en/latest/frameworks/espidf.html)

