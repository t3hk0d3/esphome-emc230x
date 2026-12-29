# EMC230x for ESPHome

An ESPHome external component for Microchip's EMC2301, EMC2302, EMC2303 and EMC2305, I2C controllers for one to five PWM fans with speed measurement.

> **This is an AI-driven project.** The design, code, tests and documentation are written by Anthropic's Claude, under the direction of a human maintainer. Check it yourself before you trust it with cooling that matters.

**Not tested on hardware yet.** The logic is tested on the PC against a simulated chip, and the examples compile for the ESP32-C6 with ESPHome 2026.10.2 and ESP-IDF 5.5.6.

| Chip | Fans | I2C address | Tested on hardware |
|---|---|---|---|
| EMC2301 | 1 | `0x2F` | no |
| EMC2302 | 2 | `0x2E` (EMC2302-1) or `0x2F` (EMC2302-2) | no |
| EMC2303 | 3 | `0x2C`, `0x2D`, `0x2E`, `0x2F`, `0x4C` or `0x4D`, set by a resistor | no |
| EMC2305 | 5 | the same six | no |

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

fan:
  - platform: emc230x
    emc230x_id: fan_chip
    channel: 1
    name: "Fan 1"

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

`@main` is the newest state. To stay on one version, name a [release](https://github.com/t3hk0d3/esphome-emc230x/releases) instead, for example `@v0.3.0`. The README of that version lists the keys it knows.

`scan: false` matters: a bus scan touches the chip at every start, before the driver has put the fans in a safe state. ESPHome scans by default, so the component warns if you forget it.

Instead of the `fan`, a channel can have an `output`, for `climate:` or your own automations, or a `number` for a [target speed](#target-speeds-experimental).

Complete examples: [timer.yaml](examples/timer.yaml), [on-request.yaml](examples/on-request.yaml) and, for target speeds, [rpm.yaml](examples/rpm.yaml).

## Examples for each chip

They replace everything from `emc230x:` on in the configuration above.

### EMC2301

```yaml
emc230x:
  id: fan_chip
  model: EMC2301  # its address is always 0x2F, so it can be left out
  update_interval: 1s

fan:
  - platform: emc230x
    emc230x_id: fan_chip
    channel: 1
    name: "Fan 1"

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

### EMC2302

```yaml
emc230x:
  id: fan_chip
  model: EMC2302
  address: 0x2E  # EMC2302-1; the EMC2302-2 has 0x2F
  update_interval: 1s
  stagger_time: 2s  # 1s by default

output:
  - platform: emc230x
    emc230x_id: fan_chip
    id: fan_1_pwm
    channel: 1
  - platform: emc230x
    emc230x_id: fan_chip
    id: fan_2_pwm
    channel: 2

sensor:
  - platform: emc230x
    emc230x_id: fan_chip
    channel: 1
    name: "Fan 1 RPM"
  - platform: emc230x
    emc230x_id: fan_chip
    channel: 2
    name: "Fan 2 RPM"
```

### EMC2303

```yaml
emc230x:
  id: fan_chip
  model: EMC2303
  address: 0x2C  # set by a resistor: 0x2C to 0x2F, 0x4C or 0x4D
  update_interval: 1s
  tach_edges: 3  # targets from 280 RPM

number:
  - platform: emc230x
    emc230x_id: fan_chip
    channel: 1
    name: "Fan 1 Target"
    max_value: 2000
    initial_value: 900
  - platform: emc230x
    emc230x_id: fan_chip
    channel: 2
    name: "Fan 2 Target"
    max_value: 2000
    initial_value: 900

output:
  - platform: emc230x
    emc230x_id: fan_chip
    id: fan_3_pwm
    channel: 3
```

### EMC2305

```yaml
emc230x:
  id: fan_chip
  model: EMC2305
  address: 0x4D  # set by a resistor: 0x2C to 0x2F, 0x4C or 0x4D
  update_interval: 1s
  channels: [1, 2, 3]  # 4 and 5 run at full speed

output:
  - platform: emc230x
    emc230x_id: fan_chip
    id: fan_1_pwm
    channel: 1
  - platform: emc230x
    emc230x_id: fan_chip
    id: fan_2_pwm
    channel: 2
  - platform: emc230x
    emc230x_id: fan_chip
    id: fan_3_pwm
    channel: 3
```

### Two chips on one bus

```yaml
emc230x:
  - id: front_fans
    model: EMC2305
    address: 0x4C
    update_interval: 1s
  - id: rear_fans
    model: EMC2303
    address: 0x4D
    update_interval: 1s

output:
  - platform: emc230x
    emc230x_id: front_fans
    id: front_fan_1_pwm
    channel: 1
  - platform: emc230x
    emc230x_id: rear_fans
    id: rear_fan_1_pwm
    channel: 1
```

Each chip has its own address, updates and failures. Each address can be used once per bus, so up to six EMC2303 and EMC2305 fit on one, but only one EMC2302 of each version and one EMC2301, which has the same address as the EMC2302-2. For more, use a second bus or a multiplexer.

### Any of the four chips

```yaml
emc230x:
  id: fan_chip
  model: auto  # and no address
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
```

See [`model: auto`](#model-auto) for its limits.

## Which chip is it?

**The driver checks the chip at every start.** It reads the product ID before it writes anything:

- **The right model:** the start goes on.
- **Another chip of the family:** the driver does not control it, because it could leave fans off that it does not know of. It only switches the chip's watchdog on, even with `watchdog: false`, and leaves it alone. With one update per second, all fans are at full speed after about 7 s and stay there. The log names both models and the line to change.
- **Any other device:** the driver writes nothing to it.

**You do not know the address?** Enter any that the model can have. If no update has worked 3 s after the first one, the driver looks once at the six possible addresses, except those of your other `emc230x` entries, and logs what it finds, for example:

```
Found an EMC2303. To use it, set 'model: EMC2303' and 'address: 0x2C'
```

It only reports these chips and does not use them.

### `model: auto`

The driver looks for the chip by itself and uses it, so one firmware fits boards with different chips. Leave `address` out.

| On the bus | What happens |
|---|---|
| one chip | The driver uses it until the ESP32 restarts, even if it drops out in between. |
| none | The updates fail, and the driver keeps looking. |
| several | It controls none of them, and only switches their watchdogs on, so all their fans go to full speed. The log lists them. |

- **It is for one chip per bus.** The YAML refuses it next to another `emc230x` on the same bus, or behind a multiplexer with one in front of it. If there is a second chip that the YAML does not mention, and the right one does not answer, the driver takes the wrong one, and nobody controls the other.
- **Other kinds of devices** at `0x2C` to `0x2F`, `0x4C` or `0x4D` are asked for their ID, too: at every search until a chip is found, and once when a named model does not answer. That sends them the byte `0xFD`. Most devices take it for a register number and do nothing, but some simple ones, such as digital potentiometers, may take it for a value.
- **Fans that the chip does not have** cannot be refused before flashing. Their fans, outputs and targets do nothing, and their sensors are unknown. There is one warning in the log if you have listed them under `channels`.

## Fans

The `fan` platform makes a channel a fan with 100 speeds, for example in Home Assistant.

- **Off is 0 %.** Switching it on without a speed gives the last one, or 100 % if there is none.
- **At the start** it depends on `restore_mode`, but a fan that is on always turns:

| `restore_mode` | A state has been saved | None has been saved |
|---|---|---|
| `RESTORE_DEFAULT_ON` (default) | as saved, on or off | on, 100 % |
| `ALWAYS_ON` | on, at the saved speed | on, 100 % |
| `NO_RESTORE` | on, 100 % | on, 100 % |
| the others | as in ESPHome | as in ESPHome |

- **It shows what you asked for,** also while the watchdog has the fan at full speed, or while a stopped fan waits for its turn. It does not follow `set_duty()` or `set_target_rpm()`.
- **One control per channel:** the YAML refuses a `fan` on a channel that has another `fan`, an `output` or a `number` as well.

**Do not use ESPHome's `speed` fan on an `output` instead,** or set `restore_mode: NO_RESTORE` there. In every other mode it starts at speed 0 as long as no speed has been saved, even if it shows as on. With `NO_RESTORE` the fan runs at full speed until something sets a speed, but ESPHome shows it as off until then.

## Staggered start

A fan draws the most current when it starts from standstill. So that not all of them do that together, the driver starts stopped fans one after the other, `stagger_time` apart:

- **Stopped** means that the chip drives the channel at 0 %. That is so after power-on, unless a resistor on the board of an EMC2303 or EMC2305 sets another power-on speed, and later whenever you set 0 %.
- **One update starts at most one fan,** the one that has waited longest. So the real gap is a multiple of the time between two updates. With five stopped fans, one update per second and the default of `1s`, the last fan starts about 4 s after the first.
- **At its turn** a fan gets the speed you want at that moment. One with a target speed first gets full speed, until it has been measured turning.
- **Channels that are not in use** wait as well. After power-on they come last, and then run at full speed.
- **Nobody else waits:** a fan that turns already follows at once, and so does a stopped fan if no other has just started.
- **A stopped fan that you want at 0 %** stays off, also when the driver starts.
- **If the updates stop,** the chip's watchdog starts the fans that are still waiting, together. That is why nothing is staggered with `watchdog: false` or after `set_watchdog(false)`.

What it cannot do:

- **The chip's own starts are not staggered:** a power-on speed that a resistor sets, and the watchdog. The watchdog also runs after power-on, so the first update has to come within 4 s, or the chip starts all fans together.
- **Several chips** do not wait for each other.
- **Inverted outputs** that other firmware left behind mislead it once: a turning fan can then count as stopped, and is stopped until its turn.
- **Fans that turn slowly and all go to full speed** are not staggered. `ramp_time` helps there.
- **The ALERT pin** can go low while a fan waits, with `fan_alerts: true`. The stall flag of the driver leaves waiting fans out.

## Target speeds (experimental)

Instead of a percentage, a channel can get a speed in RPM, and the chip then holds that speed by itself:

```yaml
number:
  - platform: emc230x
    emc230x_id: fan_chip
    channel: 1
    name: "Fan 1 Target"
    max_value: 2000
```

**Experimental** means: no fan has been held at a speed by this driver yet. How steadily the chip does it, and what it does without a tach signal, has only been read in the data sheet. See [Open questions](#open-questions).

- **Until there is a target,** the fan runs at full speed. After a start that is until something sets the number, unless it has `initial_value` or `restore_value`.
- **The chip takes over only a fan that has just been measured turning.** A fan that stands still or turns too slowly to be measured therefore runs at full speed for an update or two first.
- **Without a valid tach signal** the driver takes the fan back to full speed. With one update per second that takes about 6 s, or 15 s if the reading freezes. A fan that stalls and restarts again and again is taken back too. It stays at full speed for 30 s, whatever targets are set, and then the chip gets another try if the fan is measured turning. So a fan whose signal keeps failing speeds up and slows down again and again. A percentage works at any time.
- **If the updates stop,** the chip's watchdog ends the speed control and sets full speed, as for percentages.
- **Percentages and targets** can be mixed on one chip. On one channel the last one set wins, so do not give a channel both an `output` and a `number`. Next to a `fan` the YAML refuses both.

The tach signal is judged only at updates, so **run about one update per second.** A signal is lost when an update finds it bad 5 s or more after the first bad one. A reading counts as frozen when it has been exactly the same for 10 s and 10 updates. With an update every 3 s, that is up to 9 s for a dead signal and 36 s for a frozen one; with one every 60 s, which needs `watchdog: false`, 2 minutes and 10 to 11 minutes.

The lowest target is 280 RPM with `tach_edges: 3` and 559 RPM with 5, times the multiplier. That is about 10 % above the lowest speed the chip can measure.

What to watch out for:

- **A false tach signal that looks like a turning fan,** such as steady noise on an open wire, cannot be recognised. The chip then slows the fan down to `min_drive`.
- **A fan that stops at `min_drive`** needs a higher one. The driver takes such a fan back to full speed and logs a warning.
- **With `watchdog: false`** nothing ends the speed control when the updates stop, and nobody checks the tach signal any more.
- **When the speed control ends,** the fan falls back to the last percentage it was given before, until the driver's next write a fraction of a millisecond later. If exactly that write fails, it stays there until a retry succeeds or the watchdog expires.
- **`ramp_time`** applies to percentages only.
- **`number.set` with a value outside the limits,** or one that is not a number, is dropped by ESPHome before the driver sees it, and the old target stays. For calculated targets use `set_target_rpm()`, which gives full speed for a value that is not a number.
- **The stall flag** can come and go while the chip tries to restart a fan.

## YAML keys

### `emc230x`

| Key | Values | Default | Meaning |
|---|---|---|---|
| `model` | `EMC2301`, `EMC2302`, `EMC2303`, `EMC2305`, `auto` | required | Checked at every start. `auto`: [found by the driver](#model-auto). |
| `address` | one that the model can have | required; `0x2F` for the EMC2301 | Not with `auto`. Two entries on one bus cannot have the same. |
| `update_interval` | time or `never` | required | `never`: only `run_update()` runs updates. There is no default, because a timer nobody asked for would defeat the chip's watchdog. With the watchdog on, at most 3 s. |
| `channels` | list of 1 to 5, or as many as the model has | all the model has | The channels in use. **The others run at full speed,** so that a forgotten fan is loud and not off. |
| `watchdog` | true, false | true | The chip's watchdog. |
| `pwm_frequency` | `26kHz`, `19.5kHz`, `4.9kHz`, `2.4kHz` | `26kHz` | 4-pin PC fans want 21 to 28 kHz. |
| `tach_edges` | 3, 5, 7, 9 | 5 | Edges per measurement. A two-pole fan gives 5 per turn. Fewer edges measure slower fans. |
| `tach_multiplier` | 1, 2, 4, 8 | 1 | The chip's range setting. Higher values measure fast fans more finely and slow ones not at all. |
| `ramp_time` | `0s`, or `0.5s` to `25.5s` | `0s` (off) | Longest time for a change from 0 to 100 %. |
| `stagger_time` | `0s`, or `0.1s` to `5s` | `1s` | Time between the starts of two stopped fans; `0s` starts them together. A gap that is up to 10 % short counts as enough. Needs `watchdog: true`. |
| `noise_filter` | true, false | true | The chip's filter on the tach inputs. |
| `min_drive` | `10%` to `100%` | `20%` | The lowest percentage the chip may use to hold a target speed. No effect on percentages you set. |
| `fan_alerts` | true, false | false | A stall on a channel in use pulls the ALERT pin low. An expired watchdog does so in either case. |

RPM readings assume two-pole fans, which nearly all PC fans are. The lowest speed that can be measured is 251 RPM with 3 edges and 502 RPM with 5, times the multiplier.

### Platforms

All of them take `emc230x_id`.

| Platform | Keys | Value |
|---|---|---|
| `fan` | `channel`, and the keys that all ESPHome fans have | On, off and a speed in %; see [Fans](#fans). |
| `output` | `id`, `channel` | A float output. A level that is not a number means full speed. `inverted` and `power_supply` are refused, because they would undo full speed after a failure. |
| `number` | `channel`, `min_value`, `max_value`, `step`, `initial_value`, `restore_value` | The target speed in RPM; see below. |
| `sensor`, `type: rpm` (default) | `channel` | RPM. 0: stopped or too slow to measure. Unknown: no reading. |
| `sensor`, `type: failed_transfers` | | I2C transfers that failed since the start. |
| `sensor`, `type: chip_resets` | | How often an update found that the chip had lost its settings, for example after a dip in its supply. A reset while transfers fail as well is not counted. |
| `binary_sensor` | `channel` | The chip's own stall flag. |

Keys of the `number`:

| Key | Values | Default |
|---|---|---|
| `channel` | one of the chip's `channels` | required |
| `min_value` | RPM, not below the lowest target | the lowest target, rounded up to a multiple of `step` |
| `max_value` | RPM, above `min_value`, at most 16000 | 3000 |
| `step` | RPM | 10 |
| `initial_value` | RPM, from `min_value` to `max_value` | none |
| `restore_value` | true, false: use the last target again after a restart, if it is still within the limits | false |

The number shows the last target that was set through it. It does not follow `set_target_rpm()`, `set_duty()` or an `output`.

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
  UpdateResult run_update();                        // the only call that accesses the chip

  void set_duty(uint8_t channel, uint8_t duty);     // 0-255, sent with the next update, or at a stopped fan's turn
  void set_target_rpm(uint8_t channel, float rpm);  // the chip holds this speed, from the next update
  bool is_rpm_controlled(uint8_t channel) const;    // the chip is holding a target on this channel
  RpmReading get_rpm(uint8_t channel) const;
  bool is_stalled(uint8_t channel) const;

  bool is_lost() const;                             // an update failed 3 s or more after the last OK
  uint32_t get_failed_transfers() const;
  uint32_t get_chip_resets() const;

  void set_watchdog(bool enabled);                  // these two take effect
  void set_tach_edges(uint8_t edges);               // with the next update
  void set_paused(bool paused);                     // true: run_update() makes no access
};
```

Call `run_update()` about once a second, and only when your code has really decided on the speeds.

| Result | What happened | The fans |
|---|---|---|
| `OK` | Readings are fresh, all speeds were written. | at your speeds; stopped ones may still wait for their turn |
| `STARTED` | The start sequence worked. No readings yet. Expect this once after every start and after every failure. | At full speed until the next `OK`. With [staggering](#staggered-start), stopped ones wait for their turn, or stay off if you want 0 %. |
| `FAILED` | A transfer failed, the chip had lost its settings, or it is not [the right one](#which-chip-is-it). | As they were. If the chip reset, at its power-on speed, which a resistor on the board sets and which can be 0. The next call that reaches the right chip brings full speed, to stopped fans one after the other. |
| `WAITING` | No access. The chip is being left alone so that its watchdog can expire. | at full speed after 4 s |
| `PAUSED` | No access, because of `set_paused(true)`. | at full speed after 4 s |

The last two rows need `watchdog: true`. After anything but `OK` there are no readings: `get_rpm()` gives `NO_READING`, and `is_stalled()` and `is_rpm_controlled()` give false. A channel runs at 255 until something sets its duty, and the duty of a channel that is not in use is ignored.

The last call of `set_duty()` and `set_target_rpm()` wins. It is fine to repeat the same target before every update.

| `set_target_rpm()` with | Effect |
|---|---|
| a speed from the lowest target to 16000 | The channel changes to that target. |
| a lower speed, 0 or a negative one | Ignored, with an error in the log. The channel keeps what it had. |
| not a number, or above 16000 | Full speed, with an error in the log. |
| a channel that is not in use | Ignored, with an error in the log. |

If `set_tach_edges()` puts a target below the lowest one, its channel changes to full speed.

## What the driver does

- **Start sequence,** at the first update and after every failure: check of the product ID; watchdog on; outputs not inverted; then, for each channel that the chip has, ramp off, speed control off and full speed, unless the fan is stopped and has to wait for its turn or is to stay off; the other settings; then everything is read back. The chip keeps its registers while the ESP32 restarts, which is why the order matters.
- **Every update** first checks that the chip still has its settings, then reads speeds and stall flags, and writes your speeds last, percentages changed or not, targets when they change. The first failed transfer ends the update.
- **A chip that does not answer:** after 3 s without a good update it is tried only every 5 s, because more frequent attempts could keep its watchdog from expiring.

## What it cannot do for you

- With a timer, a stopped control loop goes unnoticed. Use `never` and `run_update()` if that matters.
- If the firmware crashes before the first update, only the watchdog setting from the previous run helps.
- If nothing calls `run_update()` any more, the sensors keep their last value.
- The fans of an EMC2301 or EMC2302 are always off after power-on. They start with the first update, or through the chip's own watchdog after 4 s.
- Not every fan stops at 0 %, and some do not start at a low duty.

## Open questions

The data sheet leaves these open, and they are still to be checked on a real chip:

- **Whether traffic to other devices on the same bus restarts a chip's watchdog.** The wording can be read both ways. If it does, a chip that is left alone may never go to full speed while something else on the bus is in use.
- Whether the product IDs are those of the data sheet. The driver refuses a chip with any other.
- Whether an EMC2301, EMC2302 or EMC2303 takes every `pwm_frequency`. The driver sets only the bits of the fans the chip has.
- Whether the speed register reads 0 for a channel that is off after power-on. The staggered start depends on it.
- Whether the bus traffic before the first update, or only a speed written to the chip, holds off the watchdog that runs after power-on.
- What count the chip gives for a stopped fan. The driver expects one near full scale.
- Whether stalls are detected while the watchdog runs. If not, the stall flag is of no use with `watchdog: true`.
- Whether `ramp_time: 0.8s` works. It needs a step that one section of the data sheet allows and another does not. `0.9s` is safe.
- Whether the ramp also applies when the watchdog expires.
- How accurate the reading is below 500 RPM.

For target speeds:

- **What the count and the flags show when the tach wire is pulled while the chip holds a target.** The most important one. With one update per second, the fan should be at full speed about 6 s later, or 15 s if the count freezes.
- Whether the chip holds a target without hunting, at low speeds and in the middle.
- What the fan does when the chip takes over, from full speed and from a percentage.
- How much the count of a steady fan jitters. The driver takes a count that stays exactly the same for 10 s for a dead signal.
- How long a large change of the target takes.
- Whether the speed control ends when the watchdog expires, and starts again afterwards.

## Development

`make test` runs all tests, `make lint` checks the formatting, `make compile` builds the examples. Needed: a C++20 compiler, GoogleTest, pytest, clang-format and ESPHome with its ESP-IDF tools installed. Conventions: [STYLEGUIDE.md](STYLEGUIDE.md).

Written from Microchip's data sheet DS20006532A.

## Licence

[MIT](LICENSE)
