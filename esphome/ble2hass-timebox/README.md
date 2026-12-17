# Timebox Mini ESPHome Bluetooth Proxy

This folder contains the complete ESPHome firmware source for the `ble2hass`
ESP32 board that bridges Home Assistant to a Divoom Timebox Mini over Bluetooth
Classic RFCOMM.

The Home Assistant integration talks to this firmware as if it were a TCP
Bluetooth proxy. The firmware listens on TCP port `7777`, connects to the
Timebox Mini on RFCOMM channel `4`, and forwards Divoom protocol frames in both
directions.

## Files

- `ble2hass.yaml` - ESPHome node configuration.
- `components/timebox_proxy/` - local ESPHome external component.
- `secrets.example.yaml` - required secrets without real values.
- `tests/` - lightweight source checks for humans and AI agents.

Do not commit `secrets.yaml`, `.esphome/`, or firmware binaries from local
builds.

## Hardware

- ESP32 board with Bluetooth Classic support. The current deployed board uses
  `esp32dev`.
- Divoom Timebox Mini paired/reachable by Bluetooth Classic.
- Home Assistant with the Timebox Mini integration configured to connect to the
  ESPHome node hostname, usually `ble2hass.local`, on port `7777`.

This is not an ESPHome BLE proxy. Timebox Mini control uses Bluetooth Classic
SPP/RFCOMM, not BLE.

## Configure

Copy the example secrets file next to `ble2hass.yaml`:

```sh
cp secrets.example.yaml secrets.yaml
```

Fill in:

- `wifi_ssid`
- `wifi_password`
- `api_encryption_key`
- `ota_password` or migrate to ESPHome OTA encryption
- `timebox_mac`

The `timebox_mac` value is the Timebox Mini Bluetooth MAC address.

## Build

From this directory:

```sh
esphome compile ble2hass.yaml
```

On the Home Assistant ESPHome add-on, the equivalent command is:

```sh
docker exec app_5c53de3b_esphome esphome compile /config/esphome/ble2hass.yaml
```

If this whole folder is copied under `/config/esphome/ble2hass-timebox`, compile:

```sh
docker exec app_5c53de3b_esphome esphome compile /config/esphome/ble2hass-timebox/ble2hass.yaml
```

Keep the relative `external_components` path intact so ESPHome can find
`components/timebox_proxy`.

## Upload

Over OTA:

```sh
esphome upload ble2hass.yaml --device ble2hass.local
```

On the Home Assistant ESPHome add-on:

```sh
docker exec app_5c53de3b_esphome esphome upload /config/esphome/ble2hass.yaml --device ble2hass.local
```

For the folder layout above:

```sh
docker exec app_5c53de3b_esphome esphome upload /config/esphome/ble2hass-timebox/ble2hass.yaml --device ble2hass.local
```

## Tests

Run the source checks from the repository root:

```sh
python3 -m unittest discover esphome/ble2hass-timebox/tests
```

These tests are intentionally small. They verify that the firmware bundle is
self-contained, avoids checked-in secrets/build artifacts, and keeps the ESPHome
2026.9 Bluetooth Classic fix:

```python
from esphome.components.esp32 import request_bluetooth
request_bluetooth()
```

Without that call, ESPHome 2026.9 can compile Arduino `BluetoothSerial.h`
without exposing the ESP-IDF `bt` component headers, causing
`esp_gap_bt_api.h: No such file or directory`.

## ESPHome updates

Keep the component under `/config/esphome/components/timebox_proxy/` alongside
the device YAML's local `external_components` configuration. Device Builder
copies it into the build directory each time it generates the firmware.

ESPHome 2026.12.1 uses Arduino-ESP32 4.0.0. The Arduino 4 branch starts
BluetoothSerial as an initiator and connects using BTAddress and the configured
RFCOMM channel. Arduino 4 requires authentication, so check the connection
sensor and send a display command after flashing. Arduino 3 retains the
previous connection options.

Use `BTAddress::fromEspBdAddr` for the ESP-IDF address. The raw constructor
expects the octets in reverse order and can compile successfully while
connecting to the wrong address.

On 2026-12-17, the ESPHome 2026.12.1 OTA update passed the reconnect test.
Home Assistant reported the Bluetooth link online, and two read-only volume
queries (command `0x09`) returned valid checksums and the pre-update value.

## Previous deployment

This source set was deployed to Home Assistant at:

```text
/config/esphome/components/timebox_proxy
```

and compiled with ESPHome `2026.9.0` on `2026-09-20`. The compile produced:

```text
/config/esphome/.esphome/build/ble2hass/build/firmware.factory.bin
/config/esphome/.esphome/build/ble2hass/build/firmware.ota.bin
/config/esphome/.esphome/build/ble2hass/build/firmware.elf
```

The OTA upload to `ble2hass.local` / `192.168.2.209` completed successfully.

## Notes For Future Agents

Keep this firmware boring. The component is a TCP-to-RFCOMM bridge; moving text
support belongs in the Home Assistant Timebox protocol layer unless firmware
transport behavior itself is broken.

Before editing the component, verify with:

```sh
python3 -m unittest discover esphome/ble2hass-timebox/tests
esphome compile esphome/ble2hass-timebox/ble2hass.yaml
```

If ESPHome or Arduino-ESP32 removes default `BluetoothSerial` support in a
future release, replace this component with an ESP-IDF SPP implementation rather
than patching generated build files under `.esphome/` or `/data/build`.
