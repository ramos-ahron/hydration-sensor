#ifdef CONFIG_SHELL
#include "common/enum_to_string.h"
#include "fsm/state_machine.h"
#include "ui/led.h"

#include <string.h>

#include <zephyr/shell/shell.h>

SHELL_SUBCMD_SET_CREATE(hs_cmds, (hs));
SHELL_CMD_REGISTER(hs, &hs_cmds, "Sensor commands", NULL);

static int cmd_press(const struct shell *sh, size_t argc, char **argv)
{
    ARG_UNUSED(argc);
    if (strcmp(argv[1], "short") == 0) {
        fsm_post(STATE_EVENT_BUTTON_SHORT);
    } else if (strcmp(argv[1], "long") == 0) {
        fsm_post(STATE_EVENT_BUTTON_LONG);
    } else {
        shell_error(sh, "usage: hs press <short|long>");
        return -EINVAL;
    }
    return 0;
}
SHELL_SUBCMD_ADD((hs), press, NULL, "Inject a button press: hs press <short|long>", cmd_press, 2,
                 0);

static int cmd_led(const struct shell *sh, size_t argc, char **argv)
{
    ARG_UNUSED(argc);
    ARG_UNUSED(argv);
    shell_print(sh, "led=%s", led_color_to_string(led_current()));
    return 0;
}
SHELL_SUBCMD_ADD((hs), led, NULL, "Show the LED color being driven", cmd_led, 1, 0);
#endif
