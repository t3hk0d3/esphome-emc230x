# EMC230x for ESPHome

An ESPHome external component for Microchip's EMC2305, an I2C controller for five PWM fans with speed measurement.

> **This is an AI-driven project.** The design, code, tests and documentation are written by Anthropic's Claude, under the direction of a human maintainer. Check it yourself before you trust it with cooling that matters.

**Not tested on hardware yet.** The logic is tested on the PC against a simulated chip, and the examples compile for the ESP32-C6 with ESPHome 2026.10.2 and ESP-IDF 5.5.6.

| Chip | Supported | Tested on hardware |
|---|---|---|
| EMC2305 | yes | no |
| EMC2301, EMC2302, EMC2303 | not yet | no |

## The idea

The chip has a watchdog: 4 seconds after the last I2C access it sets every fan to full speed. Any access restarts those 4 seconds, so a driver that polls the chip on its own hides that the code choosing the speeds has stopped.

This driver accesses the chip only inside an update. You choose who asks for one:

- **a timer** (`update_interval: 1s`), which is simple, or
- **your own code** (`update_interval: never` and a call to `run_update()`). If your code stops, the traffic stops, and the fans go to full speed.

## Smallest configuration

```yaml
external_components:
  - source: github://t3hk0d3/esphome-emc230x@main
    components: [emc230x]

i2c:
  sda: 19
  scl: 18
  scan: false

emc230x:
  id: fan_chip
  model: EMC2305
  address: 0x4D
  update_interval: 1s

output:
  - platform: emc230x
    emc230x_id: fan_chip
    id: fan_1_pwm
    channel: 1

sensor:
  - platform: emc230x
    emc230x_id: fan_chip
    channel: 1
    name: "Fan 1 RPM"

binary_sensor:
  - platform: emc230x
    emc230x_id: fan_chip
    channel: 1
    name: "Fan 1 Stall"
```

`scan: false` matters: a bus scan touches the chip at every start, before the driver has put the fans in a safe state. ESPHome scans by default, so the component warns if you forget it.

**With ESPHome's `fan:`, set `restore_mode: RESTORE_DEFAULT_ON` or `ALWAYS_ON`.** By default ESPHome switches a `fan:` off at every start, and the driver passes that on.

Complete examples: [timer.yaml](examples/timer.yaml) and [on-request.yaml](examples/on-request.yaml).

## YAML keys

### `emc230x`

| Key | Values | Default | Meaning |
|---|---|---|---|
| `model` | `EMC2305` | required | |
| `address` | I2C address | required | Set by a resistor on the board. |
| `update_interval` | time or `never` | required | `never`: only `run_update()` runs updates. There is no default, because a timer nobody asked for would defeat the chip's watchdog. With the watchdog on, at most 3 s. |
| `channels` | list of 1 to 5 | all | The channels in use. **The others run at full speed,** so that a forgotten fan is loud and not off. |
| `watchdog` | true, false | true | The chip's watchdog. |
| `pwm_frequency` | `26kHz`, `19.5kHz`, `4.9kHz`, `2.4kHz` | `26kHz` | 4-pin PC fans want 21 to 28 kHz. |
| `tach_edges` | 3, 5, 7, 9 | 5 | Edges per measurement. A two-pole fan gives 5 per turn. Fewer edges measure slower fans. |
| `tach_multiplier` | 1, 2, 4, 8 | 1 | The chip's range setting. Higher values measure fast fans more finely and slow ones not at all. |
| `ramp_time` | `0s`, or `0.5s` to `25.5s` | `0s` (off) | Longest time for a change from 0 to 100 %. |
| `noise_filter` | true, false | true | The chip's filter on the tach inputs. |
| `fan_alerts` | true, false | false | A stall on a channel in use pulls the ALERT pin low. An expired watchdog does so in either case. |

RPM readings assume two-pole fans, which nearly all PC fans are. The lowest speed that can be measured is 251 RPM with 3 edges and 502 RPM with 5, times the multiplier.

### Platforms

All of them take `emc230x_id`.

| Platform | Keys | Value |
|---|---|---|
| `output` | `id`, `channel` | A float output. A level that is not a number means full speed. `inverted` and `power_supply` are refused, because they would undo full speed after a failure. |
| `sensor`, `type: rpm` (default) | `channel` | RPM. 0: stopped or too slow to measure. Unknown: no reading. |
| `sensor`, `type: failed_transfers` | | I2C transfers that failed since the start. |
| `sensor`, `type: chip_resets` | | How often an update found that the chip had lost its settings, for example after a dip in its supply. A reset while transfers fail as well is not counted. |
| `binary_sensor` | `channel` | The chip's own stall flag. |

## C++ interface

Header `esphome/components/emc230x/emc230x.h`, namespace `esphome::emc230x`. Channels count from 1. Call it from ESPHome's main loop only, in lambdas or from another component.

```cpp
enum class UpdateResult : uint8_t { OK, STARTED, FAILED, WAITING, PAUSED };
enum class RpmState : uint8_t { NO_READING, STOPPED, TURNING };

struct RpmReading {
  RpmState state;
  float rpm;  // 0 unless state is TURNING
};

class EMC230xComponent : public PollingComponent, public i2c::I2CDevice {
 public:
  UpdateResult run_update();                      // the only call that accesses the chip

  void set_duty(uint8_t channel, uint8_t duty);   // 0-255, sent with the next update
  RpmReading get_rpm(uint8_t channel) const;
  bool is_stalled(uint8_t channel) const;

  bool is_lost() const;                           // an update failed 3 s or more after the last OK
  uint32_t get_failed_transfers() const;
  uint32_t get_chip_resets() const;

  void set_watchdog(bool enabled);                // these two take effect
  void set_tach_edges(uint8_t edges);             // with the next update
  void set_paused(bool paused);                   // true: run_update() makes no access
};
```

Call `run_update()` about once a second, and only when your code has really decided on the speeds.

| Result | What happened | The fans |
|---|---|---|
| `OK` | Readings are fresh, all speeds were written. | at your speeds |
| `STARTED` | The start sequence worked. No readings yet. Expect this once after every start and after every failure. | at full speed until the next `OK` |
| `FAILED` | A transfer failed, or the chip had lost its settings. | As they were. If the chip reset, at its power-on speed, which a resistor on the board sets and which can be 0. The next call that reaches the chip brings full speed. |
| `WAITING` | No access. The chip is being left alone so that its watchdog can expire. | at full speed after 4 s |
| `PAUSED` | No access, because of `set_paused(true)`. | at full speed after 4 s |

The last two rows need `watchdog: true`. After anything but `OK` there are no readings: `get_rpm()` gives `NO_READING` and `is_stalled()` gives false. A channel runs at 255 until something sets its duty, and the duty of a channel that is not in use is ignored.

## What the driver does

- **Start sequence,** at the first update and after every failure: watchdog on; RPM mode and ramp off, outputs not inverted; full speed on all five channels; the other settings; then everything is read back. The chip keeps its registers while the ESP32 restarts, which is why the order matters.
- **Every update** first checks that the chip still has its settings, then reads speeds and stall flags, and writes your speeds last, changed or not. The first failed transfer ends the update.
- **A chip that does not answer:** after 3 s without a good update it is tried only every 5 s, because more frequent attempts could keep its watchdog from expiring.

## What it cannot do for you

- With a timer, a stopped control loop goes unnoticed. Use `never` and `run_update()` if that matters.
- If the firmware crashes before the first update, only the watchdog setting from the previous run helps.
- If nothing calls `run_update()` any more, the sensors keep their last value.
- Not every fan stops at 0 %, and some do not start at a low duty.

## Open questions

The data sheet leaves these open, and they are still to be checked on a real chip:

- What count the chip gives for a stopped fan. The driver expects one near full scale.
- Whether stalls are detected while the watchdog runs. If not, the stall flag is of no use with `watchdog: true`.
- Whether `ramp_time: 0.8s` works. It needs a step that one section of the data sheet allows and another does not. `0.9s` is safe.
- Whether the ramp also applies when the watchdog expires.
- How accurate the reading is below 500 RPM.

## Development

`make test` runs all tests, `make lint` checks the formatting, `make compile` builds both examples. Needed: a C++20 compiler, GoogleTest, pytest, clang-format and ESPHome with its ESP-IDF tools installed. Conventions: [STYLEGUIDE.md](STYLEGUIDE.md).

Written from Microchip's data sheet DS20006532A.

## Licence

[MIT](LICENSE)
