# Connected message devices

Two small devices that send messages, drawings and light signals to each other over the internet. I built them for use in Amsterdam and Bonaire.

| Standby screen | Menu | Switched off |
|---|---|---|
| ![Device with blinking eyes and a smile on its screen](images/standby-eyes.jpg) | ![Device showing its menu: Games, Messages, Clocks, Wi-Fi](images/menu.jpg) | ![Device with the screen off, showing the board, screen, LED and two buttons](images/device-off.jpg) |

## What they do

- Send preset messages, drawings and light signals to the other device
- Keep messages for a device that is switched off and deliver them when it is back online
- Draw on a phone and see the drawing on the small screen
- Play small games (Dino, Snake, Flappy Bird, Tic-tac-toe, Hangman) and share scores
- Show the local time in both cities
- Change Wi-Fi, messages and cloud settings without changing the code

## Who did what

- **Me:** choosing the features, wiring and building both devices, setting up Wi-Fi and the cloud broker, and testing on the hardware
- **AI:** the code was written by an AI assistant (Claude) from my requirements and test feedback
- **Draw pad page:** adapted from "OLED Draw Pad" by Tech By Nandhu (MIT License)

## Parts, per device

- NodeMCU ESP8266
- 0.96" SSD1306 OLED screen (I2C)
- 2 push buttons
- 1 LED and a 220 ohm resistor

## Wiring

| Part | NodeMCU pin |
|---|---|
| Screen VCC / GND | 3V3 / G |
| Screen SCL / SDA | D1 / D2 |
| Button A | D5 and G |
| Button B | D6 and G |
| LED | D0, through the resistor, to G |

## How it works

Each device connects to Wi-Fi and then to an MQTT broker, a cloud service that passes messages between them. The connection is encrypted. If one device is off, the broker keeps its messages until it reconnects.

## Setup

1. Open `connected_message_devices/connected_message_devices.ino` in the Arduino IDE.
2. Install the ESP8266 board package and these libraries: Adafruit SSD1306, WiFiManager, WebSockets (Markus Sattler) and MQTT (Joel Gaehwiler).
3. In the SETTINGS part, fill in your own broker address, username, password, pair ID and update PIN. Never upload these to GitHub.
4. Set `DEVICE_SIDE` to `0` for the first device and `1` for the second, and upload the sketch to each one.
5. On the device, open the Wi-Fi menu and follow the steps on the screen.
