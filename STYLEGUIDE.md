# Styleguide

## Layers

- The core includes no ESPHome header, so it builds and runs on the PC: `registers`, `tach_monitor`, `search`, `fan_level` and `driver`. `emc230x.h/.cpp` and the platforms connect it to ESPHome.
- No register number outside `registers.h`.
- The chip is accessed only inside `run_update()`. Setters, `setup()`, `dump_config()` and the platforms never touch the bus.
- Register 0xEF (software lock) is never written.

## C++

- C++20, formatted by `.clang-format` (`make lint`).
- ESPHome's naming: `CamelCase` types, `snake_case` functions and variables, `UPPER_CASE` constants and enumerators. Private and protected members end in an underscore and are reached through `this->`.
- Channels count from 1, as in the data sheet.

## Errors

- A failed transfer is a return value, and it is never ignored. No exceptions.
- An invalid argument returns false and changes nothing. The exception is a missing or too high speed: it gives full speed.
- The core does not log. The component does, once per event and not once per update.

## Python

ESPHome's own style: 4 spaces, double quotes, constants as `CONF_…`, `async def to_code(config: ConfigType) -> None`. No formatter is set up.

## YAML

- Keys and ids in snake_case, entity names in Title Case.
- Every duration and frequency carries its unit.

## Tests

- They live in `components/emc230x/test/`, one file per unit. ESPHome does not copy that folder into a build.
- C++: GoogleTest, `TEST(<Unit>_<method>, <scenario>__<effect>)`, one test per effect. The driver is tested against `FakeChip`, never against a board.
- YAML: pytest, running the installed `esphome`.
- `make test` runs everything. Write the test first and see it fail.

## Comments

Only for what the code cannot show: why, an order that matters, a data sheet section. The data sheet is Microchip DS20006532A; it is not part of this repository.

## Commits

`feat:`, `fix:`, `test:`, `docs:` or `chore:`, then a short sentence in the imperative.
