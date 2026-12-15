/* clicker.c - 連點功能（組員 A） */
#include <windows.h>
#include "app.h"

void click_once(int button)
{
    INPUT in[2] = {0};

    in[0].type = INPUT_MOUSE;   /* 按下 */
    in[1].type = INPUT_MOUSE;   /* 放開 */
    if (button == BUTTON_RIGHT) {
        in[0].mi.dwFlags = MOUSEEVENTF_RIGHTDOWN;
        in[1].mi.dwFlags = MOUSEEVENTF_RIGHTUP;
    } else {
        in[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        in[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
    }
    SendInput(2, in, sizeof(INPUT));
}

int clicker_run(const Settings *s)
{
    int done = 0;

    /* TODO(組員 A) 1：加上雙擊模式 */
    /* TODO(組員 A) 2：加上隨機間隔，例如設定值的正負 20% */
    /* TODO(組員 A) 3：統計總點擊數和花費時間，並在結束後顯示 */
    while (done < s->count) {
        click_once(s->button);
        done++;
        if (wait_ms(s->interval_ms)) break;     /* 按 F6 或 F8 就停 */
    }
    return done;
}
