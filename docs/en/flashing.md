# How to flash

[Русская версия](../flashing.md)

This guide is written for Windows 10 and 11 and for a person who has never flashed a microcontroller. At the end the board has the Troll Bot firmware and the sounds on it, and the boot log runs in the terminal window.

The firmware compiles, but has not run on hardware yet. If a step does not go as described, see the table at the end and [troubleshooting.md](troubleshooting.md).

## What you need

1. A Windows computer with internet access.
2. An ESP32-S3-DevKitC-1 N16R8 board.
3. A USB cable with data lines. A charge-only cable does not fit.

You do not need the other modules for flashing. You can flash the board on its own, before you assemble the robot.

## 1. Install Python

1. Open `https://www.python.org/downloads/` and download the installer for Windows. You need Python 3.10 or newer.
2. Run the installer. In the first window, tick "Add python.exe to PATH".
3. Click "Install Now" and wait for the installation to finish.
4. Open PowerShell: press Win+X and choose "Terminal" or "Windows PowerShell".
5. Check the installation with a command.

```
python --version
```

The answer is a version number, for example `Python 3.10.9`.

Type all commands from this guide in PowerShell or in the cmd command prompt. A pioarduino build does not work from Git Bash.

## 2. Install PlatformIO

PlatformIO builds the firmware and uploads it to the board. It installs with one command.

```
pip install platformio
```

Check the installation.

```
pio --version
```

If PowerShell answers that the `pio` command is not found, the program was installed into a folder that is not in `PATH`. There are two ways to work without editing `PATH`.

The first way: call PlatformIO through Python. In all commands of this guide, type `python -m platformio` in place of `pio`.

```
python -m platformio --version
```

The second way: call `pio.exe` by its full path. The number 310 in the path means Python 3.10. For Python 3.12 the folder is `Python312`.

```
& "$env:APPDATA\Python\Python310\Scripts\pio.exe" --version
```

In the cmd command prompt the same path is written like this.

```
"%APPDATA%\Python\Python310\Scripts\pio.exe" --version
```

## 3. Get the code

Put the project in a short path, for example `C:\troll_bot`. In Windows a file path is limited to 260 characters, and the build creates deeply nested folders. From a folder like `C:\Users\name\Documents\projects\...` the build may fail.

If Git is installed, clone the repository.

```
git clone https://github.com/olerast67/troll-bot.git C:\troll_bot
```

If Git is not installed, download the archive.

1. Open the repository page `https://github.com/olerast67/troll-bot`.
2. Click the green "Code" button and choose "Download ZIP".
3. Unpack the archive.
4. Rename the unpacked folder to `troll_bot` and move it to the root of drive C. The file `platformio.ini` must be at `C:\troll_bot\platformio.ini`.

Go to the project folder. Run all following commands from it.

```
cd C:\troll_bot
```

## 4. Connect the board

The ESP32-S3-DevKitC-1 board has two USB connectors. One is labelled `USB`, the other `UART`. On clones the second connector may be labelled `COM`.

Plug the cable into the `USB` connector.

| Connector | Where it leads | Flashing | Robot log |
|---|---|---|---|
| `USB` | Directly into the chip, pins GPIO 19 and 20. | Works. | Visible. The firmware is built with the flag `ARDUINO_USB_CDC_ON_BOOT=1` and writes the log to this port. |
| `UART` | Into the chip through a converter chip. | Works if Windows has the driver for the converter. | Not visible. |

Through the `USB` connector one cable carries both flashing and the log. Windows 10 and 11 need no separate driver for it.

Check that the computer sees the board.

```
pio device list
```

A port like `COM5` appears in the list. If the list is empty, change the cable and check that it is plugged into the `USB` connector.

## 5. Generate the sounds

The sounds of the robot are synthesised by a script. There are no recordings in the repository. The script creates 13 wav files in the `data/sounds` folder.

```
python tools/gen_sounds.py
```

If the robot has no MAX98357A amplifier, skip this step and step 8. Without wav files the buzzer plays every sound.

Put your own sounds in the same folder under the same names. Format: 16 kHz, mono, 16-bit PCM.

## 6. Build

The firmware is built in two versions from one code base. The version is set by the environment in `platformio.ini`.

| Environment | Which robot |
|---|---|
| `esp32s3_full` | Full: with wheels, cliff sensors and six servos. |
| `esp32s3_lite` | Lite: no chassis, three servos. The MPU6050 detects a lift. |

```
pio run -e esp32s3_full
```

```
pio run -e esp32s3_lite
```

`pio run` without an environment builds Full. The name `esp32s3` is kept for older commands and also builds Full. The result is at `.pio\build\esp32s3_full\firmware.bin` or `.pio\build\esp32s3_lite\firmware.bin`.

On the first build PlatformIO downloads the pioarduino platform and the libraries. This needs internet access. The next builds are faster. A successful build ends with a line that contains the word `SUCCESS`.

## 7. Upload the firmware

```
pio run -e esp32s3_full -t upload
```

For Lite replace `esp32s3_full` with `esp32s3_lite` in this and in the following commands.

PlatformIO finds the port of the board by itself. If several devices with COM ports are connected to the computer, give the port explicitly. Take the port number from the output of `pio device list`.

```
pio run -e esp32s3_full -t upload --upload-port COM5
```

The upload ends with a line that contains the word `SUCCESS`. After it the board restarts.

### Manual entry into download mode

If the upload stops with the error `Failed to connect to ESP32-S3`, the board did not enter download mode by itself. Put it there with the buttons.

1. Press and hold the `BOOT` button.
2. Press and release the `RESET` button. On some boards it is labelled `RST`.
3. Release the `BOOT` button.
4. Repeat the upload command.
5. After the upload press `RESET`. The board does not restart by itself from manual mode.

In the finished robot the `BOOT` button works as the fake power button. This does not get in the way of flashing: download mode starts only if `BOOT` is pressed at the moment of reset.

## 8. Upload the sounds

```
pio run -e esp32s3_full -t uploadfs
```

The command writes the contents of the `data` folder to the LittleFS partition on the board. The partition is 7.9 MB.

## 9. Watch the log

```
pio device monitor
```

The port speed of 115200 is set in `platformio.ini`. To leave the monitor, press Ctrl+C. Close the monitor before the next firmware upload, otherwise the port is busy.

Press `RESET` on the board and watch the boot log. On reset the port disappears from the system for a second, and the monitor reconnects by itself. Each log line starts with a time and a file name, followed by the message.

| Log message | What it means |
|---|---|
| `Troll Bot fw 0.1.0` | The firmware has started. |
| `face: 128x128 ready` | The display is initialised. |
| `IMU: MPU6050 ready` | The MPU6050 sensor answers. |
| `ToF: VL53L0X ready at 0x29` | The rangefinder answers. |
| `servos: PCA9685 ready` | The servo board answers. |
| `radar: frames arriving` | The radar sends data. |
| `wifi: access point` and the name `TROLL-xxxx` | The robot has started its own access point. |
| `boot done` | Boot is finished. |

After `boot done` come the lines tagged `[BOOT]`: version, reset reason, modules found, memory, settings and the network address. You can type commands into the serial monitor, for example `status` and `selftest`. The commands and the log tags are described in [testing.md](testing.md).

If a module is not connected, a line with its name and the words `not found`, `no answer` or `MISSING` appears in the log once. The robot keeps working. According to the code, a board without a single module also reaches the `boot done` line.

While the battery divider is not soldered to the board, put a jumper between GPIO 1 and GND. The firmware decides that no battery is connected when it sees less than 2.5 V on the input: the log shows the line `no battery measured`, and the robot does not react to a low charge. A floating input may read a voltage between 2.5 and 3.35 V. Then the firmware takes it for an empty battery and goes to deep sleep about 20 seconds after `boot done`. In deep sleep the COM port disappears from the system. You can wake the board with the `RESET` button.

At every boot the log has the line `settings: device password`. It holds the device password: you need it for the access point, the web panel and the update over Wi-Fi.

## 10. Update over Wi-Fi

When the robot is assembled and connected to the home network, you do not need a cable to update it. Connecting to the network is described in [first-boot.md](first-boot.md).

### From the command line

The robot accepts an update only with the device password. The command takes the password from the environment variable `TROLL_OTA_PASSWORD`. Set it in the same PowerShell window before the upload. Do not write the password into `platformio.ini`: the file is in the repository.

```
$env:TROLL_OTA_PASSWORD = "device password"
pio run -e esp32s3_full_ota -t upload
```

For Lite the environment is called `esp32s3_lite_ota`. The old name `esp32s3_ota` builds Full. The `esp32s3_full_ota` environment looks for the robot on the network by the name `troll.local`. If the name of the robot was changed in the panel or the computer cannot find it, give the address explicitly. The address of the robot is shown in the header of the web panel.

```
pio run -e esp32s3_full_ota -t upload --upload-port 192.168.1.50
```

Upload the sounds over Wi-Fi like this.

```
pio run -e esp32s3_full_ota -t uploadfs
```

On the first update over Wi-Fi the Windows firewall asks for permission for Python. Allow access on private networks: during the update the robot connects to the computer.

### From the browser

1. Build the firmware with `pio run -e esp32s3_full` or `pio run -e esp32s3_lite`. The file appears at `.pio\build\esp32s3_full\firmware.bin` or `.pio\build\esp32s3_lite\firmware.bin`. A Full firmware on a Lite robot waits for cliff sensors and keeps the wheels blocked; a Lite firmware on a Full robot does not drive.
2. Open the web panel of the robot and go to the Update tab («Обновление»).
3. In the Firmware block («Прошивка») choose the file `firmware.bin` and click «Загрузить прошивку» (upload firmware).
4. Wait for the message «Записано, робот перезагружается» (written, the robot is restarting).

For the sounds, build the file system image first.

```
pio run -e esp32s3_full -t buildfs
```

Upload the file `.pio\build\esp32s3_full\littlefs.bin` or `.pio\build\esp32s3_lite\littlefs.bin` in the File system block («Файловая система») on the same tab. The sounds are the same for both versions.

The update from the browser is protected by the same login `troll` and device password as the whole panel. For the time of the update the robot stops and falls asleep. The connection is not encrypted: the robot is made for a home network. Do not connect it to an open network.

## Another display

By default the firmware is built for the 1.44 inch TFT on ST7735S. For the 1.5 inch OLED on SSD1351, open `platformio.ini`, find the line `-DTROLL_PANEL_ST7735=1` and replace it with `-DTROLL_PANEL_SSD1351=1`. Then repeat steps 6 and 7.

## If the upload failed

| What you see | Cause | What to do |
|---|---|---|
| PowerShell says that the `pio` command is not found. | The folder with `pio.exe` is not in `PATH`. | Type `python -m platformio` in place of `pio`, or call `pio.exe` by the full path from step 2. |
| `pio device list` shows no port. | The cable has no data lines, the cable is in the `UART` connector without a driver, or the board is asleep. | Take another cable, plug it into the `USB` connector, press `RESET`. |
| The port was there and disappeared a few seconds after boot. | The firmware went to deep sleep: the GPIO 1 input floats and reads the voltage of an empty battery. | Put a jumper between GPIO 1 and GND and press `RESET`. |
| Error `Failed to connect to ESP32-S3`. | The board did not enter download mode. | Enter download mode with the `BOOT` and `RESET` buttons as described in step 7. |
| The upload stops in the middle. | The cable or the USB port cannot hold the speed of 921600. | In `platformio.ini` replace `upload_speed = 921600` with `upload_speed = 460800`. |
| Error `could not open port` and the words `Access is denied`. | The port is used by the monitor or another program. | Close the monitor with Ctrl+C and repeat the upload. |
| The build fails with an error about a file that was not found, and the path has many nested folders. | The file path is longer than 260 characters. | Move the project to `C:\troll_bot` and build again. |
| The build fails in Git Bash. | The pioarduino platform does not build from Git Bash. | Run the same command in PowerShell or cmd. |
| The first build stops while downloading. | No connection to the server, or the antivirus interferes. | Check the internet connection and repeat `pio run`. |
| The board restarts in a loop, the log has the line `Brownout detector was triggered`. | The supply voltage sags. | Disconnect the servos and motors from the 5V pin of the board, take another cable and USB port. The power scheme is in [wiring.md](wiring.md). |
| The monitor is open but shows no lines. | The cable is in the `UART` connector, or the board has already booted. | Move the cable to the `USB` connector and press `RESET`. |
| After `uploadfs` the buzzer still plays the sounds. | The `data/sounds` folder was empty: step 5 was skipped. | Do step 5 and repeat step 8. |
| The update over Wi-Fi says `Authentication Failed`. | The variable `TROLL_OTA_PASSWORD` is empty or holds the wrong password. | Take the password from the line `settings: device password` in the log and set the variable again. |
| The update over Wi-Fi says `No response from the ESP`. | The robot is asleep, is on another network, or the firewall blocks access. | Wake the robot with a touch on the head, check the network, give the address with `--upload-port`, allow Python in the firewall. |
