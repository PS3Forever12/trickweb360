/* SPDX-License-Identifier: GPL-2.0-only */
#include "ui.h"
#include "xsdk/kernel.h"

bool ui_input(struct ui_state *ui, uint16_t pressed, bool pointer, int x, int y)
{
    if (pressed & INPUT_GAMEPAD_Y) {
        ui->open = !ui->open;
        ui->address_visible = true;
        return true;
    }
    if (!ui->open)
        return false;
    if (pressed & (INPUT_GAMEPAD_B | INPUT_GAMEPAD_BACK)) {
        ui->open = false;
        return true;
    }
    if (pressed & INPUT_GAMEPAD_DPAD_UP)
        ui->selection = 0;
    if (pressed & INPUT_GAMEPAD_DPAD_DOWN)
        ui->selection = 1;
    if ((pressed & INPUT_GAMEPAD_A) &&
        (pointer ? (x >= 4 && x < UI_WIDTH - 4 && y >= 96 && y < 130) : ui->selection == 1))
        ui->status = ui_export_log();
    return true;
}
