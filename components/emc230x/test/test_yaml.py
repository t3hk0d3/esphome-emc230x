"""YAML that must be accepted or refused, checked with the installed ESPHome."""

from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import subprocess

import pytest

COMPONENTS = Path(__file__).resolve().parents[2]

HEADER = f"""
esphome:
  name: emc230x-test
esp32:
  board: esp32-c6-devkitc-1
  framework:
    type: esp-idf
logger:
external_components:
  - source:
      type: local
      path: {COMPONENTS}
i2c:
  sda: 19
  scl: 18
  scan: false
"""

SMALLEST = """
emc230x:
  id: chip
  model: EMC2305
  address: 0x4D
  update_interval: 1s
"""

ALL_KEYS = """
emc230x:
  id: chip
  model: EMC2305
  address: 0x4D
  update_interval: never
  channels: [1, 2, 3, 4]
  watchdog: false
  pwm_frequency: 19.5kHz
  tach_edges: 3
  tach_multiplier: 4
  ramp_time: 0.8s
  stagger_time: 0s
  noise_filter: false
  fan_alerts: true
  min_drive: 10%
output:
  - platform: emc230x
    emc230x_id: chip
    id: pwm_2
    channel: 2
sensor:
  - platform: emc230x
    emc230x_id: chip
    channel: 2
    name: "Fan 2 RPM"
  - platform: emc230x
    emc230x_id: chip
    type: failed_transfers
    name: "Failed Transfers"
  - platform: emc230x
    emc230x_id: chip
    type: chip_resets
    name: "Chip Resets"
binary_sensor:
  - platform: emc230x
    emc230x_id: chip
    channel: 2
    name: "Fan 2 Stall"
number:
  - platform: emc230x
    emc230x_id: chip
    id: target_3
    channel: 3
    name: "Fan 3 Target"
    min_value: 1200
    max_value: 4000
    step: 50
    initial_value: 2000
    restore_value: true
"""

TWO_CHIPS = """
emc230x:
  - id: chip_a
    model: EMC2305
    address: 0x4D
    update_interval: never
    tach_edges: 3
    stagger_time: 2.5s
  - id: chip_b
    model: EMC2305
    address: 0x4C
    update_interval: 2s
    channels: [5]
    min_drive: 100%
number:
  - platform: emc230x
    emc230x_id: chip_a
    id: target_a
    channel: 1
    name: "A 1 Target"
  - platform: emc230x
    emc230x_id: chip_b
    id: target_b
    channel: 5
    name: "B 5 Target"
sensor:
  - platform: emc230x
    emc230x_id: chip_a
    channel: 1
    name: "A 1"
  - platform: emc230x
    emc230x_id: chip_b
    channel: 5
    name: "B 5"
"""

POWER_SUPPLY = """
power_supply:
  id: supply
  pin: 5
"""

SECOND_BUS = """
i2c:
  - id: bus_a
    sda: 19
    scl: 18
    scan: false
  - id: bus_b
    sda: 21
    scl: 22
    scan: false
"""

MULTIPLEXER = """
tca9548a:
  address: 0x70
  i2c_id: bus_main
  channels:
    - bus_id: bus_a
      channel: 0
    - bus_id: bus_b
      channel: 1
"""

ADDRESSES = {
    "EMC2301": [0x2F],
    "EMC2302": [0x2E, 0x2F],
    "EMC2303": [0x2C, 0x2D, 0x2E, 0x2F, 0x4C, 0x4D],
    "EMC2305": [0x2C, 0x2D, 0x2E, 0x2F, 0x4C, 0x4D],
}


def chip(model: str, address: int | None = None, chip_id: str = "chip", bus: str | None = None) -> str:
    """One entry of the list under `emc230x:`."""
    lines = [f"- id: {chip_id}", f"  model: {model}", "  update_interval: 1s"]
    if address is not None:
        lines.append(f"  address: 0x{address:02X}")
    if bus is not None:
        lines.append(f"  i2c_id: {bus}")
    return "".join(f"  {line}\n" for line in lines)


def chips(*entries: str) -> str:
    return "emc230x:\n" + "".join(entries)


# Three chips on one bus and a fourth on another one, so that every chip has other addresses to skip in a search
FOUR_CHIPS = SECOND_BUS + chips(
    chip("EMC2303", 0x2C, "chip_a", "bus_a"),
    chip("EMC2302", 0x2E, "chip_b", "bus_a"),
    chip("EMC2305", 0x4D, "chip_c", "bus_a"),
    chip("EMC2301", None, "chip_d", "bus_b"),
)

NOT_IN_USE = "Channel 5 is not in the channels list of chip"
FAN_1 = "name: Fan\n    channel: 1"
CHANNELS_1_TO_4 = SMALLEST + "  channels: [1, 2, 3, 4]\n"


def without(key: str) -> str:
    return "\n".join(line for line in SMALLEST.splitlines() if key not in line)


def platform(kind: str, keys: str) -> str:
    return CHANNELS_1_TO_4 + f"{kind}:\n  - platform: emc230x\n    emc230x_id: chip\n    {keys}\n"


ACCEPTED = {
    "smallest": SMALLEST,
    "all_keys": ALL_KEYS,
    "two_chips": TWO_CHIPS,
    "update_interval_3s": SMALLEST.replace("1s", "3s"),
    "update_interval_5s_watchdog_off": SMALLEST.replace("1s", "5s") + "  watchdog: false\n",
    "bus_scan": SMALLEST,
    "ramp_time_0s": SMALLEST + "  ramp_time: 0s\n",
    "ramp_time_0.5s": SMALLEST + "  ramp_time: 0.5s\n",
    "ramp_time_25.5s": SMALLEST + "  ramp_time: 25.5s\n",
    "stagger_time_0s": SMALLEST + "  stagger_time: 0s\n",
    "stagger_time_0.1s": SMALLEST + "  stagger_time: 0.1s\n",
    "stagger_time_5s": SMALLEST + "  stagger_time: 5s\n",
    "stagger_time_missing_watchdog_off": SMALLEST + "  watchdog: false\n",
    "min_drive_10%": SMALLEST + "  min_drive: 10%\n",
    "min_drive_100%": SMALLEST + "  min_drive: 100%\n",
    "number_only_channel": platform("number", "name: Target\n    channel: 1"),
    "number_update_interval_60s": platform("number", "name: Target\n    channel: 1").replace(
        "update_interval: 1s", "update_interval: 60s\n  watchdog: false"
    ),
    "number_update_interval_never": platform("number", "name: Target\n    channel: 1").replace(
        "update_interval: 1s", "update_interval: never"
    ),
    "number_restore_without_initial_value": platform("number", "name: Target\n    channel: 1\n    restore_value: true"),
    "number_multiplier_8_with_max_value": platform("number", "name: Target\n    channel: 1\n    max_value: 8000").replace(
        "number:", "  tach_multiplier: 8\nnumber:"
    ),
    **{
        f"{model}_at_0x{address:02X}": chips(chip(model, address))
        for model, addresses in ADDRESSES.items()
        for address in addresses
    },
    "emc2301_without_address": chips(chip("EMC2301")),
    "model_in_lower_case": chips(chip("emc2303", 0x2C)),
    "emc2303_all_channels": chips(chip("EMC2303", 0x2C) + "    channels: [1, 2, 3]\n"),
    "auto": chips(chip("auto")),
    "auto_with_channels": chips(chip("auto") + "    channels: [1, 5]\n"),
    "auto_output_on_channel_5": chips(chip("auto"))
    + "output:\n  - platform: emc230x\n    emc230x_id: chip\n    id: pwm\n    channel: 5\n",
    "four_chips": FOUR_CHIPS,
    "same_address_on_two_buses": SECOND_BUS
    + chips(chip("EMC2305", 0x4D, "chip_a", "bus_a"), chip("EMC2305", 0x4D, "chip_b", "bus_b")),
    "same_address_behind_a_multiplexer": MULTIPLEXER
    + chips(chip("EMC2305", 0x4D, "chip_a", "bus_a"), chip("EMC2305", 0x4D, "chip_b", "bus_b")),
    "auto_on_both_channels_of_a_multiplexer": MULTIPLEXER
    + chips(chip("auto", None, "chip_a", "bus_a"), chip("auto", None, "chip_b", "bus_b")),
    "auto_in_front_of_a_multiplexer": MULTIPLEXER
    + chips(chip("auto", None, "chip_a", "bus_main"), chip("EMC2305", 0x4D, "chip_b", "bus_b")),
    "chips_around_a_multiplexer": MULTIPLEXER
    + chips(chip("EMC2305", 0x2C, "chip_a", "bus_main"), chip("EMC2305", 0x4D, "chip_b", "bus_b")),
    "auto_and_another_chip_on_two_buses": SECOND_BUS
    + chips(chip("auto", None, "chip_a", "bus_a"), chip("EMC2305", 0x4D, "chip_b", "bus_b")),
    "auto_on_two_buses": SECOND_BUS + chips(chip("auto", None, "chip_a", "bus_a"), chip("auto", None, "chip_b", "bus_b")),
    "fan_only_channel": platform("fan", FAN_1),
    "fan_restore_mode": platform("fan", FAN_1 + "\n    restore_mode: ALWAYS_OFF"),
    "fan_on_the_same_channel_of_another_chip": chips(chip("EMC2305", 0x4C, "chip_a"), chip("EMC2305", 0x4D, "chip_b"))
    + "fan:\n  - platform: emc230x\n    emc230x_id: chip_a\n    name: Fan\n    channel: 1\n"
    + "output:\n  - platform: emc230x\n    emc230x_id: chip_b\n    id: pwm\n    channel: 1\n",
    "fan_and_output_on_two_channels": platform("fan", FAN_1)
    + "output:\n  - platform: emc230x\n    emc230x_id: chip\n    id: pwm\n    channel: 2\n",
    "fan_and_sensors_on_one_channel": platform("fan", FAN_1)
    + "sensor:\n  - platform: emc230x\n    emc230x_id: chip\n    name: RPM\n    channel: 1\n"
    + "binary_sensor:\n  - platform: emc230x\n    emc230x_id: chip\n    name: Stall\n    channel: 1\n",
    "pwm_frequency_4.9kHz": SMALLEST + "  pwm_frequency: 4.9kHz\n",
    "pwm_frequency_2.4kHz": SMALLEST + "  pwm_frequency: 2.4kHz\n",
}

# name: (YAML, the error). ESPHome also prints the YAML it refuses, so a key name alone would prove nothing.
REFUSED = {
    "no_update_interval": (without("update_interval"), "'update_interval' is a required option"),
    "no_address": (without("address"), "'address' is a required option"),
    "no_model": (without("model"), "'model' is a required option"),
    "model_emc2304": (chips(chip("EMC2304", 0x2F)), "Unknown value 'EMC2304'"),
    **{
        f"{model}_at_0x{address:02X}": (
            chips(chip(model, address)),
            f"An {model} cannot have the address 0x{address:02X}, only {', '.join(f'0x{it:02X}' for it in ADDRESSES[model])}",
        )
        for model, address in [("EMC2301", 0x2E), ("EMC2302", 0x2D), ("EMC2303", 0x4E), ("EMC2305", 0x2B)]
    },
    **{
        f"{model}_without_address": (chips(chip(model)), "'address' is a required option")
        for model in ["EMC2302", "EMC2303"]
    },
    "emc2301_with_channel_2": (
        chips(chip("EMC2301") + "    channels: [1, 2]\n"),
        "Channel 2 does not exist: an EMC2301 has 1 fan",
    ),
    "emc2303_with_channel_4": (
        chips(chip("EMC2303", 0x2C) + "    channels: [4]\n"),
        "Channel 4 does not exist: an EMC2303 has 3 fans",
    ),
    "emc2302_output_on_channel_3": (
        chips(chip("EMC2302", 0x2E))
        + "output:\n  - platform: emc230x\n    emc230x_id: chip\n    id: pwm\n    channel: 3\n",
        "Channel 3 is not in the channels list of chip",
    ),
    "auto_with_address": (chips(chip("auto", 0x2F)), "'model: auto' finds the address by itself"),
    "auto_with_channel_6": (chips(chip("auto") + "    channels: [6]\n"), "value must be at most 5"),
    "same_address_twice": (
        chips(chip("EMC2305", 0x2F, "chip_a"), chip("EMC2301", None, "chip_b")),
        "chip_a and chip_b have the same address 0x2F on the same I2C bus",
    ),
    "auto_and_another_chip_on_the_bus": (
        chips(chip("EMC2305", 0x4D, "chip_a"), chip("auto", None, "chip_b")),
        "'model: auto' is for a single chip on the bus, but chip_a is on it too",
    ),
    "auto_behind_a_multiplexer_with_a_chip_in_front_of_it": (
        MULTIPLEXER + chips(chip("EMC2305", 0x4D, "chip_a", "bus_main"), chip("auto", None, "chip_b", "bus_b")),
        "'model: auto' is for a single chip on the bus, but chip_a is on it too",
    ),
    "same_address_behind_and_in_front_of_a_multiplexer": (
        MULTIPLEXER + chips(chip("EMC2305", 0x4D, "chip_a", "bus_main"), chip("EMC2305", 0x4D, "chip_b", "bus_b")),
        "chip_a and chip_b have the same address 0x4D on the same I2C bus",
    ),
    "auto_twice_on_the_bus": (
        chips(chip("auto", None, "chip_a"), chip("auto", None, "chip_b")),
        "'model: auto' is for a single chip on the bus, but chip_b is on it too",
    ),
    "update_interval_5s_watchdog_on": (SMALLEST.replace("1s", "5s"), "the watchdog would expire between updates"),
    "channels_empty": (SMALLEST + "  channels: []\n", "length of value must be at least 1"),
    "channels_with_6": (SMALLEST + "  channels: [1, 6]\n", "value must be at most 5"),
    "channels_with_0": (SMALLEST + "  channels: [0]\n", "value must be at least 1"),
    "channels_with_1_twice": (SMALLEST + "  channels: [1, 1]\n", "Channel 1 is listed more than once"),
    "tach_edges_4": (SMALLEST + "  tach_edges: 4\n", "Unknown value '4'"),
    "tach_multiplier_3": (SMALLEST + "  tach_multiplier: 3\n", "Unknown value '3'"),
    "ramp_time_0.3s": (SMALLEST + "  ramp_time: 0.3s\n", "must be 0s, or 0.5s to 25.5s"),
    "ramp_time_26s": (SMALLEST + "  ramp_time: 26s\n", "must be 0s, or 0.5s to 25.5s"),
    "stagger_time_0.05s": (SMALLEST + "  stagger_time: 0.05s\n", "must be 0s, or 0.1s to 5s"),
    "stagger_time_6s": (SMALLEST + "  stagger_time: 6s\n", "must be 0s, or 0.1s to 5s"),
    "stagger_time_1s_watchdog_off": (
        SMALLEST + "  stagger_time: 1s\n  watchdog: false\n",
        "stagger_time needs the watchdog",
    ),
    "pwm_frequency_25kHz": (SMALLEST + "  pwm_frequency: 25kHz\n", "must be 26kHz, 19.5kHz, 4.9kHz or 2.4kHz"),
    "min_drive_5%": (SMALLEST + "  min_drive: 5%\n", "The minimum drive must be 10% to 100%"),
    "min_drive_101%": (SMALLEST + "  min_drive: 101%\n", "The minimum drive must be 10% to 100%"),
    "number_without_channel": (platform("number", "name: Target"), "'channel' is a required option"),
    "number_channel_not_in_use": (platform("number", "name: Target\n    channel: 5"), NOT_IN_USE),
    "number_min_value_too_low": (
        platform("number", "name: Target\n    channel: 1\n    min_value: 550"),
        "The lowest target of chip is 559 RPM",
    ),
    "number_max_value_equal_to_min_value": (
        platform("number", "name: Target\n    channel: 1\n    min_value: 900\n    max_value: 900"),
        "max_value (900 RPM) must be above min_value (900 RPM)",
    ),
    "number_max_value_above_16000": (
        platform("number", "name: Target\n    channel: 1\n    max_value: 16001"),
        "value must be at most 16000",
    ),
    "number_multiplier_8_without_max_value": (
        platform("number", "name: Target\n    channel: 1").replace("number:", "  tach_multiplier: 8\nnumber:"),
        "max_value (3000 RPM) must be above min_value (4470 RPM). Set a higher max_value",
    ),
    "number_initial_value_too_low": (
        platform("number", "name: Target\n    channel: 1\n    initial_value: 500"),
        "initial_value must be from 560 to 3000 RPM",
    ),
    "number_initial_value_too_high": (
        platform("number", "name: Target\n    channel: 1\n    initial_value: 3001"),
        "initial_value must be from 560 to 3000 RPM",
    ),
    "number_step_0": (platform("number", "name: Target\n    channel: 1\n    step: 0"), "value must be higher than 0"),
    "fan_without_channel": (platform("fan", "name: Fan"), "'channel' is a required option"),
    "fan_channel_not_in_use": (platform("fan", "name: Fan\n    channel: 5"), NOT_IN_USE),
    "fan_and_fan": (
        platform("fan", FAN_1) + "  - platform: emc230x\n    emc230x_id: chip\n    name: Fan 2\n    channel: 1\n",
        "Channel 1 of chip is already controlled by another fan",
    ),
    "fan_and_output": (
        platform("fan", FAN_1) + "output:\n  - platform: emc230x\n    emc230x_id: chip\n    id: pwm\n    channel: 1\n",
        "Channel 1 of chip is already controlled by an output",
    ),
    "fan_and_number": (
        platform("fan", FAN_1)
        + "number:\n  - platform: emc230x\n    emc230x_id: chip\n    name: Target\n    channel: 1\n",
        "Channel 1 of chip is already controlled by a number",
    ),
    "output_channel_not_in_use": (platform("output", "id: pwm\n    channel: 5"), NOT_IN_USE),
    "output_inverted": (platform("output", "id: pwm\n    channel: 1\n    inverted: true"), "would turn full speed into off"),
    "output_power_supply": (
        POWER_SUPPLY + platform("output", "id: pwm\n    channel: 1\n    power_supply: supply"),
        "would be switched off when a level is missing",
    ),
    "sensor_channel_not_in_use": (platform("sensor", "name: RPM\n    channel: 5"), NOT_IN_USE),
    "binary_sensor_channel_not_in_use": (platform("binary_sensor", "name: Stall\n    channel: 5"), NOT_IN_USE),
    "rpm_sensor_without_channel": (platform("sensor", "name: RPM"), "'channel' is a required option"),
    "failed_transfers_sensor_with_channel": (
        platform("sensor", "name: Failed\n    type: failed_transfers\n    channel: 1"),
        "[channel] is an invalid option",
    ),
}


README = (COMPONENTS.parent / "README.md").read_text()
README_MODELS = ["EMC2301", "EMC2302", "EMC2303", "EMC2305", "auto"]


def readme_examples() -> dict[str, str]:
    """Every configuration of a chip in the README, by its heading. HEADER replaces what comes before `emc230x:`."""
    examples = {}
    for section in re.split(r"^##+ ", README, flags=re.MULTILINE)[1:]:
        title = section.splitlines()[0]
        blocks = re.findall(r"^```yaml\n(.*?)^```$", section, flags=re.MULTILINE | re.DOTALL)
        for block in blocks:
            if (start := re.search(r"^emc230x:", block, flags=re.MULTILINE)) is not None:
                examples[f"README: {title}"] = block[start.start() :]
    return examples


ACCEPTED |= readme_examples()


def run_esphome(folder: Path, yaml: str, *command: str) -> subprocess.CompletedProcess:
    """Runs without network, so that ESPHome cannot download anything."""
    folder = folder.parent / re.sub(r"[^\w.%]+", "_", folder.name)
    folder.mkdir(parents=True, exist_ok=True)
    header = HEADER.replace("scan: false", "scan: true") if folder.name == "bus_scan" else HEADER
    if yaml.startswith(MULTIPLEXER):
        header += "  id: bus_main\n"
    if yaml.startswith(SECOND_BUS):
        # The ESP32-C6 has only one bus.
        header = header[: header.index("i2c:")].replace("esp32-c6-devkitc-1", "esp32dev")
    (folder / "test.yaml").write_text(header + yaml)
    return subprocess.run(
        ["unshare", "-rn", "esphome", *command, "test.yaml"],
        cwd=folder,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        timeout=240,
        check=False,
    )


@pytest.fixture(scope="session")
def checked(tmp_path_factory) -> dict[str, subprocess.CompletedProcess]:
    """The result of `esphome config` for every case. ESPHome starts slowly, so four run at a time."""
    folder = tmp_path_factory.mktemp("config")
    cases = ACCEPTED | {name: yaml for name, (yaml, _) in REFUSED.items()}
    with ThreadPoolExecutor(max_workers=4) as pool:
        results = pool.map(lambda case: run_esphome(folder / case[0], case[1], "config"), cases.items())
        return dict(zip(cases, results))


@pytest.mark.parametrize("name", ACCEPTED)
def test_config__is_accepted(checked, name):
    assert checked[name].returncode == 0, checked[name].stdout


@pytest.mark.parametrize("model", README_MODELS)
def test_readme__has_an_example_for_every_model(model):
    assert any(f"model: {model}" in yaml for yaml in readme_examples().values())


def test_config__bus_scan_on__gives_a_warning(checked):
    assert "Set 'scan: false'" in checked["bus_scan"].stdout


def test_config__bus_scan_off__gives_no_warning(checked):
    assert "Set 'scan: false'" not in checked["smallest"].stdout


def test_config__number_and_a_long_update_interval__gives_a_warning(checked):
    assert "a lost tach signal is noticed late" in checked["number_update_interval_60s"].stdout


@pytest.mark.parametrize("name", ["number_only_channel", "number_update_interval_never"])
def test_config__number_and_a_usual_update_interval__gives_no_warning(checked, name):
    assert "a lost tach signal is noticed late" not in checked[name].stdout


@pytest.mark.parametrize("name", REFUSED)
def test_config__is_refused_with_a_message(checked, name):
    result = checked[name]
    assert result.returncode != 0, result.stdout
    assert "Failed config" in result.stdout, result.stdout
    assert REFUSED[name][1] in result.stdout, result.stdout


def generated_code(folder: Path, yaml: str) -> str:
    result = run_esphome(folder, yaml, "compile", "--only-generate")
    assert result.returncode == 0, result.stdout
    (main,) = folder.glob(".esphome/build/*/src/main.cpp")
    return main.read_text()


@pytest.fixture(scope="session")
def generated(tmp_path_factory) -> dict[str, str]:
    """The generated main.cpp of some configurations."""
    folder = tmp_path_factory.mktemp("generated")
    cases = {"all_keys": ALL_KEYS, "two_chips": TWO_CHIPS, "four_chips": FOUR_CHIPS}
    cases |= {name: ACCEPTED[name] for name in ["auto", "auto_with_channels", "fan_only_channel", "fan_restore_mode"]}
    cases["multiplexer"] = ACCEPTED["chips_around_a_multiplexer"]
    with ThreadPoolExecutor() as pool:
        return dict(zip(cases, pool.map(lambda case: generated_code(folder / case[0], case[1]), cases.items())))


@pytest.mark.parametrize(
    "expected",
    [
        ".model = emc230x::Model::EMC2305",
        ".address = 0x4D",
        ".channels_in_use = 0x0F",
        ".watchdog = false",
        ".pwm_frequency = emc230x::PwmFrequency::HZ_19531",
        ".tach_edges = 3",
        ".tach_multiplier = 4",
        ".ramp_time_ms = 800",
        ".stagger_time_ms = 0",
        ".noise_filter = false",
        ".fan_alerts = true",
        ".min_drive = 26",
        "chip->set_update_interval(4294967295UL)",
        "chip->set_i2c_bus(",
        "chip->set_rpm_sensor(2, ",
        "chip->set_stall_binary_sensor(2, ",
        "chip->set_failed_transfers_sensor(",
        "chip->set_chip_resets_sensor(",
        "EMC230xNumber(chip, 3)",
        "target_3->traits.set_min_value(1200.0f)",
        "target_3->traits.set_max_value(4000.0f)",
        "target_3->traits.set_step(50.0f)",
        "target_3->set_initial_value(2000.0f)",
        "target_3->set_restore_value(true)",
    ],
)
def test_generated_code__passes_all_keys_on(generated, expected):
    assert expected in generated["all_keys"]


@pytest.mark.parametrize(
    "expected",
    [
        ".tach_edges = 3",
        ".tach_edges = 5",
        ".channels_in_use = 0x1F",
        ".channels_in_use = 0x10",
        "chip_a->set_rpm_sensor(1, ",
        "chip_b->set_rpm_sensor(5, ",
        ".stagger_time_ms = 2500",
        ".stagger_time_ms = 1000",
        ".min_drive = 51",
        ".min_drive = 255",
        "target_a->traits.set_min_value(280.0f)",
        "target_a->traits.set_max_value(3000.0f)",
        "target_a->traits.set_step(10.0f)",
        "target_b->traits.set_min_value(560.0f)",
    ],
)
def test_generated_code__keeps_two_chips_apart(generated, expected):
    assert expected in generated["two_chips"]


def settings_of(code: str, chip_id: str) -> str:
    """The settings that a chip is created with."""
    (settings,) = [line for line in code.split(";") if f"{chip_id} = new" in line or f"new({chip_id}" in line]
    return settings


@pytest.mark.parametrize(
    ("chip_id", "expected"),
    [
        ("chip_a", [".model = emc230x::Model::EMC2303", ".address = 0x2C", ".channels_in_use = 0x07"]),
        ("chip_b", [".model = emc230x::Model::EMC2302", ".address = 0x2E", ".channels_in_use = 0x03"]),
        ("chip_c", [".model = emc230x::Model::EMC2305", ".address = 0x4D", ".channels_in_use = 0x1F"]),
        ("chip_d", [".model = emc230x::Model::EMC2301", ".address = 0x2F", ".channels_in_use = 0x01"]),
        # Bit n is POSSIBLE_ADDRESSES[n] in registers.h.
        ("chip_a", [".other_addresses = 0x24"]),
        ("chip_b", [".other_addresses = 0x21"]),
        ("chip_c", [".other_addresses = 0x05"]),
        ("chip_d", [".other_addresses = 0x00"]),
    ],
)
def test_generated_code__passes_model_and_addresses_on(generated, chip_id, expected):
    settings = settings_of(generated["four_chips"], chip_id)
    for value in expected:
        assert value in settings


@pytest.mark.parametrize(
    ("name", "expected"),
    [
        ("auto", [".address = 0x00", ".channels_in_use = 0x1F", ".channels_listed = false"]),
        ("auto_with_channels", [".address = 0x00", ".channels_in_use = 0x11", ".channels_listed = true"]),
    ],
)
def test_generated_code__passes_auto_on(generated, name, expected):
    for value in [".model = emc230x::Model::AUTO", *expected]:
        assert value in generated[name]


@pytest.mark.parametrize(
    ("name", "restore_mode"),
    [("fan_only_channel", "RESTORE_DEFAULT_ON"), ("fan_restore_mode", "ALWAYS_OFF")],
)
def test_generated_code__creates_the_fan(generated, name, restore_mode):
    assert "EMC230xFan(chip, 1)" in generated[name]
    assert f"set_restore_mode(fan::FanRestoreMode::{restore_mode})" in generated[name]


def test_generated_code__skips_a_chip_in_front_of_the_multiplexer(generated):
    # The chip behind it hears the one in front of it, but not the other way round.
    assert ".other_addresses = 0x01" in settings_of(generated["multiplexer"], "chip_b")
    assert ".other_addresses = 0x00" in settings_of(generated["multiplexer"], "chip_a")
