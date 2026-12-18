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
    int interval = s->interval_ms;
    int gap = s->double_click_gap_ms;

    /* TODO(組員 A) 2：加上隨機間隔，例如設定值的正負 20% */
    /* TODO(組員 A) 3：統計總點擊數和花費時間，並在結束後顯示 */

    /* 保險：間隔不得小於 MIN_INTERVAL_MS，避免滑鼠失控 */
    if (interval < MIN_INTERVAL_MS) interval = MIN_INTERVAL_MS;
    if (gap < MIN_INTERVAL_MS) gap = MIN_INTERVAL_MS;

    while (done < s->count) {
        if (s->double_click) {
            click_once(s->button);
            /* 兩下之間的等待也用 wait_ms，按 F6/F8 會立刻停，
               未完成的那組雙擊不計入 done。
               gap 要遠小於系統認定雙擊的視窗（約 500ms），
               應用程式才會看成一次雙擊 */
            if (wait_ms(gap)) break;
            click_once(s->button);
        } else {
            click_once(s->button);
        }
        done++;
        if (wait_ms(interval)) break;     /* 按 F6 或 F8 就停 */
    }
    return done;
}
