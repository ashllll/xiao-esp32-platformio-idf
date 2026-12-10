/*
 * Host check for the declarative menu widget (lm_menu.c): cycling an option
 * row must be total and well defined, whatever the stored value and however
 * many options the row has.
 * Built and run by tests/test_env_ui_render.py.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "lm_menu.h"

static lm_ui_t ui;
static uint32_t fake_ms;

static uint32_t port_millis(void *ctx) { (void)ctx; return fake_ms; }

static const lm_option_t opts[3] = { { 0, "OFF" }, { 1, "LOW" }, { 2, "HIGH" } };
static lm_menu_item_t item;
static lm_menu_t menu;

static void setup(uint8_t noptions)
{
    const lm_port_t port = { .millis = port_millis };
    const int32_t defaults[LM_MAX_SETTINGS] = { [LM_S_BRIGHTNESS] = 80, [LM_S_MOTION] = 100 };
    fake_ms = 0;
    lm_ui_init(&ui, &port, defaults, LM_MAX_SETTINGS);
    memset(&menu, 0, sizeof(menu));
    item = (lm_menu_item_t){
        .label = "Mode", .kind = LM_MI_OPTION,
        .setting = LM_S_USER, .options = opts, .noptions = noptions,
    };
    menu.items = &item;
    menu.n = 1;
    menu.base.ops = &lm_menu_ops;
    menu.base.title = "Test";
    menu.base.ui = &ui;
    lm_menu_ops.enter(&menu.base);
}

static void press_ok(void)
{
    const lm_event_t e = { .key = (uint8_t)LM_KEY_OK, .kind = LM_PRESS };
    assert(lm_menu_ops.key(&menu.base, e));
}

static void expect(int32_t want, const char *what)
{
    const int32_t got = lm_setting(&ui, LM_S_USER);
    if (got != want) {
        fprintf(stderr, "%s: value %d, want %d\n", what, (int)got, (int)want);
        assert(0);
    }
}

int main(void)
{
    /* An empty option table is a no-op: no index is read, the value stays. */
    setup(0);
    lm_setting_set(&ui, LM_S_USER, 3);
    press_ok();
    expect(3, "empty option table");

    /* A stored value that matches no option starts the cycle at the first. */
    setup(3);
    lm_setting_set(&ui, LM_S_USER, 7);
    press_ok();
    expect(0, "unknown value");

    /* Known values advance, and the last wraps to the first. */
    setup(3);
    lm_setting_set(&ui, LM_S_USER, 1);
    press_ok();
    expect(2, "middle value");
    press_ok();
    expect(0, "last value wraps");

    printf("lm menu OK\n");
    return 0;
}
