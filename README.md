# Seeley Breezair ESPHome Controller

An ESPHome component that gives Home Assistant full control over a Seeley Breezair (MagIQcool) evaporative cooler. It works by acting as a man-in-the-middle on the RS485 bus between the cooler unit and the wall panel — the panel continues to work normally, and Home Assistant can take or release control at any time.

![ESPHome screenshot](esphome.png)

![Wiring Diagram](wiring_diagram.svg)

## How it works

The ESP32 sits inline between the cooler (S1) and the wall panel (S2), transparently relaying all RS485 Modbus traffic. When Home Assistant sets a state, every heartbeat the panel sends to the cooler has its command register (`0x0031`) substituted with the HA value. A physical button press on the panel is detected as a genuine value change and immediately clears the HA override, returning control to the panel.

If the panel is disconnected, the ESP32 will send the command directly to the cooler after a short timeout, so HA control works in that scenario too.

## Compatible models

Tested with:

- Seeley Breezair (MagIQcool 11629F)

The protocol likely applies to other Seeley/Breezair models that use the same RS485 wall panel connector.

## Hardware

| Component | Qty | Notes |
|-----------|-----|-------|
| DFRobot FireBeetle 2 ESP32-E (DFR0654) | 1 | Main microcontroller — [Core Electronics (AU)](https://core-electronics.com.au/firebeetle-board-esp32-e-arduino-compatible.html) |
| MAX485 RS485 breakout module | 2 | One for the cooler bus, one for the panel bus — [Core Electronics (AU)](https://core-electronics.com.au/ttl-uart-to-rs485-converter-module.html) |
| RJ12 breakout module (2.54 mm pitch) | 2 | Inline connectors to the cooler and panel cables — [Core Electronics (AU)](https://core-electronics.com.au/rj11-6-pin-connector.html) |
| Female 2.54 mm pin headers (assorted) | — | For socketing the modules onto the PCB |

## Wiring

See [`wiring_diagram.svg`](wiring_diagram.svg) for the full schematic.

Pin assignments on the FireBeetle 2 ESP32-E:

| Signal | GPIO | FireBeetle label |
|--------|------|------------------|
| Cooler bus RX (S1) | GPIO16 | D11 |
| Cooler bus TX (S1) | GPIO17 | D10 |
| Cooler bus DE/RE | GPIO0 | D5 |
| Panel bus RX (S2) | GPIO26 | D3 |
| Panel bus TX (S2) | GPIO25 | D2 |
| Panel bus DE/RE | GPIO14 | D6 |

The DE and RE pins on each MAX485 module are shorted together (either via a PCB trace on the custom board, or with a wire jumper on a breadboard build).

The device sits inline between the cooler and the wall panel. Unplug the RJ12 cable from the cooler unit and reconnect both ends through this board.

## Installation

### 1. ESPHome setup

Copy the `esphome/` directory contents into your ESPHome config folder (typically `/config/esphome/` in Home Assistant OS).

Create `esphome/secrets.yaml`

```yaml
wifi_ssid: "YourNetworkName"
wifi_password: "YourNetworkPassword"
api_encryption_key: "base64-encoded-32-byte-key"
ota_password: "your-ota-password"
```

To generate an API encryption key:

```bash
python3 -c "import base64, os; print(base64.b64encode(os.urandom(32)).decode())"
```

Flash the device:

```bash
esphome run esphome/breezair.yaml
```

Or use the ESPHome dashboard to compile and flash `breezair.yaml`.

### 2. Home Assistant

Once the device is on the network, Home Assistant should auto-discover it via mDNS. Accept the ESPHome integration prompt and enter your API encryption key when asked.

The device exposes a single `climate` entity:

| Feature | Options |
|---------|---------|
| Mode | Off, Cool (pump on, at the selected fan speed), Fan only |
| Fan speed | 1 – 10 |

## Protocol reference

The wall panel communicates with the cooler using Modbus RTU over RS485 at 9600 baud. All commands are a write to slave `0x01`, register `0x0031`:

| Register value | Meaning |
|----------------|---------|
| `0x0000` | Power off |
| `0x0010` – `0x00A0` | Fan only (vent), speeds 1 – 10 (speed × 0x10) |
| `0x0012` – `0x00A2` | Cooling (pump on), speeds 1 – 10 (speed × 0x10, plus 0x02) |
| `0x0002` | Cooling, Auto fan (cooler chooses speed from its thermostat) |

The high nibble is the fan speed and the low nibble holds the mode bits. The panel also writes register `0x0190` (value 300) at power-on and polls status registers `0x0035` and `0x003B`; the cooler acknowledges every write.

Raw captured frames from reverse-engineering the protocol are in [`esphome/modbuscommands.txt`](esphome/modbuscommands.txt).

## Limitations

- The wall panel display cannot be updated externally. It is driven entirely by the panel's own state machine and ignores incoming Modbus writes. The HA entity state and the physical panel display may show different values when HA is in control.
- Only tested against the MagIQcool 11629F protocol variant.

## Licence

MIT
