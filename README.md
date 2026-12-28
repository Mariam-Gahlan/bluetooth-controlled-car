# Bluetooth-Controlled Car

A two-wheel-drive car you steer from an Android phone. An Arduino Uno reads one-letter Bluetooth commands, drives two DC motors, and shows the direction and speed on an LCD. It stops by itself if the connection goes quiet or something blocks the way.

![The car driving, turning and stopping in front of a box](media/demo.gif)

[Watch the full demo video](media/demo.mp4)

## Features

- **Eight directions:** forward, backward, spin left, spin right, and four curves
- **Ten speed levels:** 50 % to 100 % PWM, set with a slider in the app
- **Safety stop:** the car stops if no command arrives for 1 second
- **Obstacle stop:** forward motion is blocked when something is closer than 20 cm; reverse and spinning still work
- **Smooth acceleration:** 0 to 100 % in about 0.65 s, with immediate stopping
- **Live LCD:** direction, speed level and speed in percent
- **Telemetry:** wheel speeds, distance and battery reading sent as CSV over Bluetooth or USB
- **No extra libraries:** a small LCD driver is included in the sketch, and it finds the LCD address by itself

![Front, side and top views of the finished car](docs/images/car-photos.jpg)

## 3D model

![3D model of the car](docs/images/cad-iso.png)

<details>
<summary>Exploded view</summary>

![Exploded view of the 3D model](docs/images/cad-exploded.png)

</details>

| File | Use |
|---|---|
| [`cad/bluetooth_car.step`](cad/bluetooth_car.step) | Open in SolidWorks, Fusion, FreeCAD or Onshape |
| [`cad/bluetooth_car.stl`](cad/bluetooth_car.stl) | Preview on GitHub or in any mesh viewer |

The model has 98 separate parts and measures about 165 × 233 × 138 mm. Its sizes are scaled from photos and standard module dimensions, so measure your own parts before you cut or drill anything. The casters, motor tabs and sensor brackets are best guesses. Wires are left out.

## Parts

| Part | Qty | Job |
|---|---|---|
| Arduino Uno | 1 | Reads commands and sensors, controls everything |
| HC-05 Bluetooth module | 1 | Receives commands, sends telemetry (9600 baud) |
| L298N motor driver | 1 | Drives both motors; its 5 V output powers the Uno |
| 2WD chassis with gear motors and wheels | 1 | Two motors driven separately, plus ball casters |
| HC-SR04 ultrasonic sensor | 1 | Measures the distance ahead |
| 16×2 LCD with I2C adapter | 1 | Shows direction and speed |
| Battery pack, 7.4–12 V, with switch | 1 | Powers the motors through the L298N |
| Resistors 1 kΩ + 2 kΩ | 1 each | Lower the Uno's 5 V signal to 3.3 V for the HC-05 |
| Resistors 20 kΩ + 10 kΩ | 1 each | Divide the battery voltage by 3 for pin A0 |
| 1N5819 diode | 1 | Keeps USB power and the L298N 5 V output apart |

## Wiring

![Wiring diagram](docs/images/wiring.svg)

| Module | Connection to the Uno |
|---|---|
| L298N, left motor | ENA → D5, IN1 → D4, IN2 → D7 |
| L298N, right motor | ENB → D6, IN3 → D8, IN4 → D9 |
| HC-05 | TXD → D10; D11 → 1 kΩ → RXD, with 2 kΩ from RXD to GND |
| HC-SR04 | Trig → D12, Echo → D13 |
| LCD (I2C) | SDA → A4, SCL → A5 |
| Battery sense | Battery + (after the switch) → 20 kΩ → A0, with 10 kΩ from A0 to GND |
| Power | L298N 5V → 1N5819 → Uno 5V pin |

Join all grounds. Remove the ENA and ENB jumpers on the L298N, and leave the 5V-EN jumper on.

## Getting started

1. Wire the car as shown above.
2. Open [`firmware/bluetooth_car/bluetooth_car.ino`](firmware/bluetooth_car/bluetooth_car.ino) in the Arduino IDE.
3. Select **Arduino Uno** and your port, then upload.
4. Pair your phone with the HC-05. The PIN is usually `1234` or `0000`.
5. Open the **Arduino Bluetooth RC Car** app, or any Bluetooth serial terminal, and connect.
6. Lift the wheels off the ground for the first test. If a wheel turns the wrong way, swap that motor's two wires.

## Commands

| Send | Action | Send | Action |
|---|---|---|---|
| `F` | Forward | `G` | Forward-left |
| `B` | Backward | `I` | Forward-right |
| `L` | Spin left | `H` | Back-left |
| `R` | Spin right | `J` | Back-right |
| `S` | Stop | `0`–`9`, `q` | Speed level, full speed |
| `#` | Start Bluetooth telemetry | `!` | Stop Bluetooth telemetry |

Repeat the command at least once a second, or the safety stop takes over. The app does this while you hold a button.

Each telemetry line is `left %, right %, distance in cm, battery in V`, for example `77,77,35,7.8`.

## How it works

```mermaid
flowchart LR
    P[Phone app or MATLAB] <--> BT[HC-05 Bluetooth]
    BT <--> U[Arduino Uno]
    S[HC-SR04 distance] --> U
    U --> D[L298N driver] --> M[Two DC motors]
    U --> L[16x2 LCD]
    B[Battery 7.4-12 V] --> D
    D -- 5 V --> U
```

The Uno reads commands all the time and runs its control steps every 50 ms:

```mermaid
flowchart TD
    A([Start: set up pins, Bluetooth, LCD]) --> R[Read commands]
    R --> T{50 ms passed?}
    T -- no --> R
    T -- yes --> C{No command for 1 s?}
    C -- yes --> TO[Stop, LCD: TIMEOUT] --> W
    C -- no --> W[Set wheel targets]
    W --> O{Forward and closer than 20 cm?}
    O -- yes --> BL[Wheels to 0, LCD: BLOCKED] --> RP
    O -- no --> RP[Ramp up or stop, drive motors]
    RP --> X[Update LCD, send telemetry] --> R
```

## Settings

These are at the top of the sketch:

| Name | Default | What it changes |
|---|---|---|
| `TIMEOUT_MS` | 1000 | Time without a command before the car stops |
| `STOP_CM` | 20 | Distance that blocks forward motion |
| `RAMP_STEP` | 20 | Acceleration: PWM added every 50 ms |
| `LEFT_TRIM`, `RIGHT_TRIM` | 100 | Lower the faster motor if the car drifts |
| `USE_SONAR`, `USE_BATTERY` | true | Set to `false` if that part is not fitted |
| `VCC` | 5.00 | Measured voltage of the Uno 5V pin, for the battery reading |

## Test results

| Test | Result on the real car |
|---|---|
| Directions | Drove forward and backward, turned both ways, stopped on release |
| Speed levels | Drove at level 1 (55 %), level 5 (77 %) and level 6 (82 %) |
| Safety stop | Began to slow about 1.0 s after the last command, in 3 of 3 runs |
| Obstacle stop | Stopped in front of a box; reverse still worked |
| Acceleration | LCD speed rose in steps: 15, 54, then 77 % |

## Known issue

The battery voltage on the LCD reads too low (about 1–3 V in the demo). Check the 20 kΩ / 10 kΩ divider and its connection to A0 before you rely on it.

## Project structure

```
├── firmware/bluetooth_car/   Arduino sketch
├── cad/                      3D model (STEP, STL)
├── docs/images/              Wiring diagram, photos, renders
└── media/                    Demo video and GIF
```
