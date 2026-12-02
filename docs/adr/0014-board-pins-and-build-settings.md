# Board pins and build settings

The nRF52840 DK overlay and `prj.conf` hold settings whose reasons the files cannot show.

- SPI1 is off. The board file puts the SPI1 MISO pin on P1.08, and the button uses P1.08.
- `&spi2` has no pinctrl lines. The board file sets `pinctrl-0`, `pinctrl-1` and `pinctrl-names`, and the `spi2_default` and `spi2_sleep` nodes in the overlay move the pins to P1.15, P1.14 and P1.13.
- The MCP9808 temperature sensor uses the compatible `jedec,jc-42.4-temp`. Zephyr 4.0 replaced the `microchip,mcp9808` compatible with this generic binding (Zephyr 4.0 migration guide).
- The `btn_press` node (`zephyr,input-longpress`) in the overlay sets the key codes. `INPUT_KEY_A` is a short press and `INPUT_KEY_X` is a long press.
- `prj.conf` has no `CONFIG_SETTINGS_NVS=y` line. NVS is the default settings backend when `CONFIG_NVS=y` and `CONFIG_ZMS=n`.
- `CONFIG_COMPILER_WARNINGS_AS_ERRORS=y` holds the zero-warnings acceptance criterion.
- The MAX30009 does not reset when the MCU resets (ADR 0010).

The LED colors are bit masks: bit 0 is red, bit 1 is green and bit 2 is blue.
`led_update()` drives pin `i` with bit `i` of the color, and `led.h` writes each mixed color as an OR of the three base colors.

Revisit this decision when the firmware moves to a custom board.
