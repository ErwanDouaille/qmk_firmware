# LampArray (Windows Dynamic Lighting) {#lamparray}

The LampArray feature exposes the keyboard's LEDs to the host as a [HID LampArray](https://www.usb.org/sites/default/files/hut1_4.pdf) device (HID Usage Tables, section 26 "Lighting And Illumination"). On Windows 11 this makes the keyboard show up under **Settings → Personalization → Dynamic Lighting**, where Windows or any Dynamic Lighting aware application can set per-key colours.

While the host is in control its colours are drawn on top of the active RGB Matrix effect. When the host hands control back, the keyboard's own effect is shown again.

## Requirements {#requirements}

* A ChibiOS based board. LUFA and V-USB are not supported.
* [RGB Matrix](rgb_matrix). It is currently the only supported lighting backend.
* One spare USB interface and one spare interrupt IN endpoint.

## Usage {#usage}

Add the following to your `rules.mk`:

```make
LAMPARRAY_ENABLE = yes
```

No keymap code is needed. The host colours are drawn by RGB Matrix before the indicator callbacks run, so anything set from `rgb_matrix_indicators_user()` or `rgb_matrix_indicators_advanced_user()` (such as a Caps Lock indicator) stays on top of them.

`ESTIMATED_KEYBOARD_WIDTH` and `ESTIMATED_KEYBOARD_HEIGHT`, or `LAMPARRAY_WIDTH` and `LAMPARRAY_HEIGHT`, have to be defined in `config.h` (see below).

Windows remembers the descriptors of a device it has already seen. When enabling the feature on a keyboard that has been plugged in before, bump `usb.device_version` in `keyboard.json`, or remove the device in Device Manager, so the new interface is picked up.

## Configuration {#configuration}

The following can be defined in `config.h`:

|Define                        |Default                    |Description                                                                                                        |
|------------------------------|---------------------------|-------------------------------------------------------------------------------------------------------------------|
|`LAMPARRAY_WIDTH`             |`ESTIMATED_KEYBOARD_WIDTH` |Width of the device in micrometers                                                                                 |
|`LAMPARRAY_HEIGHT`            |`ESTIMATED_KEYBOARD_HEIGHT`|Height of the device in micrometers                                                                                |
|`LAMPARRAY_DEPTH`             |`30000`                    |Depth of the device in micrometers                                                                                 |
|`LAMPARRAY_KIND`              |`LAMPARRAY_KIND_KEYBOARD`  |The kind of device reported to the host                                                                            |
|`LAMPARRAY_REQUEST_QUEUE_SIZE`|`32`                       |Number of host updates buffered between two runs of the main loop. The colours of further updates are dropped      |
|`LAMPARRAY_HOST_TIMEOUT_MS`   |`0`                        |Time without host updates after which the keyboard's own lighting is shown again. `0` disables the timeout         |
|`LAMPARRAY_UPDATE_INTERVAL`   |RGB Matrix frame time      |Minimum time between two frames reported to the host, in microseconds                                              |
|`LAMPARRAY_INCOMPLETE_FRAME_TIMEOUT_MS`|`200`             |Time after which updates are shown even though the host has not flagged the frame as complete                      |
|`LAMPARRAY_AUTONOMOUS_GRACE_MS`|`2000`                    |Time during which updates are ignored after the host asked for autonomous mode                                     |
|`LAMPARRAY_MULTI_UPDATE_BLOCKS`|`1`                       |Lamps per multi update report, in blocks of 8 (1-15). Windows 11 accepted 7 but not 13 when this was tried        |

### Update interval {#update-interval}

A frame takes the host one USB control transfer per 8 lamps. Behind USB hubs a transfer can take 6 ms or more, so a keyboard with around 100 lamps needs about 80 ms per frame. If the reported update interval is shorter than that, the host produces frames faster than it can send them. Windows then no longer flags frames as complete, and animated effects would freeze if it were not for `LAMPARRAY_INCOMPLETE_FRAME_TIMEOUT_MS`. Set `LAMPARRAY_UPDATE_INTERVAL` to a value the connection can keep up with for smooth, tear-free animations.

`ESTIMATED_KEYBOARD_WIDTH` and `ESTIMATED_KEYBOARD_HEIGHT` are not generated automatically and have to be defined if `LAMPARRAY_WIDTH` and `LAMPARRAY_HEIGHT` are not.

## Behaviour while the host is in control {#host-control}

* Lamps the host has set are drawn in the host's colour, with zero intensity meaning off. Lamps the host has not set yet keep showing the active RGB Matrix effect.
* `RGB_MATRIX_TIMEOUT` is ignored, so the host's lighting does not go dark while the keyboard is idle. The LEDs are still turned off while the host is suspended.
* Turning RGB Matrix off (for example with `RM_TOGG`) also turns the host's lighting off.
* Control returns to the keyboard when the host asks for it, or when the USB connection is reset.
* A lamp update takes control again, even without a preceding control request. A host that was left believing it is in control (for example because another application handed control back) therefore recovers with its next update, without the keyboard having to be replugged. The exception is the first `LAMPARRAY_AUTONOMOUS_GRACE_MS` (2 seconds by default) after the host itself asked for autonomous mode: updates still on their way at that point are ignored, as showing them would freeze the keyboard on that frame.

### Host timeout {#host-timeout}

By default the last host colours are held until one of the above happens. If `LAMPARRAY_HOST_TIMEOUT_MS` is set, the keyboard additionally reverts to its own lighting after that time without an update, and the next update from the host takes control again. A host showing a static colour may only send it once, in which case it would be replaced by the keyboard's own lighting after the timeout.

## Lamp attributes {#lamp-attributes}

Each RGB Matrix LED is reported as one lamp:

* The position is scaled from the RGB Matrix coordinates (224x64) to the configured device size.
* LEDs flagged `LED_FLAG_UNDERGLOW` are reported as accent lamps on the bottom of the device, LEDs flagged `LED_FLAG_INDICATOR` as status lamps and everything else as control lamps.
* Lamps on a key report the basic keycode on the default layer as their input binding, which allows the host to light up specific keys.

Both can be changed by overriding the following weak functions:

```c
void    lamparray_get_lamp_impl(uint16_t lamp_id, lamparray_attributes_response_t* data);
uint8_t lamparray_get_lamp_binding_impl(uint16_t lamp_id);
```
