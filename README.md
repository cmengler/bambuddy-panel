# Bambuddy Panel

Bambuddy Panel shows one printer’s status and queue on an ESP32 touchscreen. It connects to your
[Bambuddy server](https://github.com/maziggy/bambuddy) over WiFi.

While a print runs, the panel shows progress, time remaining and temperatures. At the printer you
can pause or resume a job, record a print outcome, confirm plate clearance, assign an inventory
spool or mark maintenance done. Available actions depend on the printer, Bambuddy settings and API
key permissions.

![Simulator walkthrough of a queued print, plate clearance, filament assignment and maintenance](docs/demo.gif)

## Installation and documentation

The ESP32-2432S028R with an ST7789 display (`cyd-st7789`) has hardware test coverage for the
display, touch calibration, backlight, WiFi and Bambuddy setup, printer status and filament slots.
The other eleven board profiles have compile checks only.

1. [Identify your board and display controller](docs/boards.md). The ESP32-2432S028R comes in two
   variants that use different firmware.
2. [Flash and configure the panel](docs/get-started.md) with a USB data cable, a 2.4 GHz WiFi
   network and a Bambuddy API key. PlatformIO can install the firmware from source.
3. [Use the panel](docs/using.md) or [update an installed panel](docs/updating.md) over WiFi.

The [documentation site](https://loidolt.github.io/bambuddy-panel/) also covers
[troubleshooting](docs/troubleshooting.md), [security](docs/security.md) and the
[Bambuddy API calls](docs/api.md).

## Development and support

With PlatformIO installed, run `pio test -e test` for the native tests. The desktop simulator needs
SDL2 and libcurl. Start it with `pio run -e sim -t exec` to explore the screens with sample data.

A firmware build links one screen UI. `src/ui/default/` is the 320×240 layout: the simulator and
every board except the Guition JC4827W543. `src/ui/480x272/` is the layout for that panel. Build
it with `pio run -e jc4827w543c` (capacitive GT911) or `pio run -e jc4827w543r` (resistive
XPT2046). Other profiles, including `cyd-st7789`, build `src/ui/default/`.

| Change | Edit |
|---|---|
| What the screen says, which buttons appear, and whether a command may be sent | `src/ui/logic/`. `pio test -e test` covers this. |
| Buttons, the notice band, backlight, and colours | `src/ui/core/` |
| How the 320×240 screens are drawn | `src/ui/default/` (`ui.cpp` status, messages, and calibration; `ui_tasks.cpp`, `ui_filament.cpp`, `ui_printers.cpp`; `ui_layout.cpp` for the unit grid) |
| How the 480×272 screens are drawn | The same filenames under `src/ui/480x272/` (`ui.cpp` keeps Printing; `ui_home.cpp` is the first screen; `ui_panel.cpp` draws the other status states from `resolveView`) |

A behaviour change belongs in `logic` or `core`, so both sizes pick it up. A layout change belongs
in the folder for that size. The two screen folders are separate copies, so a pixel change in one
stays there. Icons (`src/icons.c`, from `tools/make_icons.py`) and the Sora fonts (`src/fonts/`)
are still shared. The simulator window runs `src/ui/default/`. Passing `--size` scales that
same UI to another resolution. `pio run -e sim480 -t exec` opens the 480×272 UI.

For build instructions, screenshots or new board profiles, see the
[development guide](docs/development.md) and [board contributor guide](boards/README.md).

Bambuddy Panel is an independent community project. Report panel issues in
[this repository](https://github.com/loidolt/bambuddy-panel/issues/new/choose). See
[CONTRIBUTING.md](CONTRIBUTING.md) for patch and hardware reports and [SECURITY.md](SECURITY.md) for
private reports.

## License

Panel code is available under the [MIT license](LICENSE). Bundled icons and libraries have their own
[licenses and credits](THIRD_PARTY.md).
