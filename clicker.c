/* clicker.c - 連點功能（組員 A） */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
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

/* 隨機間隔：每次等待取設定值的正負 20%，讓節奏比較自然。
   rand() % 41 - 20 得到 -20～+20；算完後一樣用 MIN_INTERVAL_MS 保底，
   避免設定值很小時抖成 0 或負數。 */
static int jitter_interval(int base)
{
    int percent = rand() % 41 - 20;
    int value = base * (100 + percent) / 100;
    if (value < MIN_INTERVAL_MS) value = MIN_INTERVAL_MS;
    return value;
}

int clicker_run(const Settings *s)
{
    int done = 0;
    int interval = s->interval_ms;
    int gap = s->double_click_gap_ms;
    DWORD start, elapsed;   /* 計時：記錄這次連點花了多久 */

    /* 保險：間隔不得小於 MIN_INTERVAL_MS，避免滑鼠失控 */
    if (interval < MIN_INTERVAL_MS) interval = MIN_INTERVAL_MS;
    if (gap < MIN_INTERVAL_MS) gap = MIN_INTERVAL_MS;

    /* 以當前時間當種子，每次執行點擊的抖動序列才不會完全一樣 */
    srand((unsigned int)time(NULL));

    start = GetTickCount();    /* 開始點之前先記下起始時間 */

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
        /* 每次等待都用抖動後的間隔；wait_ms 仍保留，F6/F8 隨時能停 */
        if (wait_ms(jitter_interval(interval))) break;
    }

    /* 結束後顯示統計：點擊數由 main.c 負責印，這裡補上花費時間。
       GetTickCount() 約 49.7 天會繞圈，但無號數扣減在繞圈後
       照樣得到正確差值，不必額外處理。 */
    elapsed = GetTickCount() - start;
    printf("花費時間：%lu 毫秒（%.2f 秒）。\n",
           (unsigned long)elapsed, elapsed / 1000.0);
    fflush(stdout);

    return done;
}
