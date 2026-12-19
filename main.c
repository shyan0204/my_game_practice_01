/* main.c - 選單、設定、整合（組長） */
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
#include "app.h"
#include "marker.h"

/* 讀一整行；讀不到就回傳 0 */
static int read_line(char *buf, int size)
{
    int i, c;
    fflush(stdout);
    if (!fgets(buf, size, stdin)) return 0;
    for (i = 0; buf[i]; i++)
        if (buf[i] == '\n') return 1;
    while ((c = getchar()) != '\n' && c != EOF) { }  /* 丟掉太長的部分 */
    return 1;
}

/* 讀整數，直到輸入落在範圍內；直接按 Enter 保留原本的值 */
static int ask_int(const char *prompt, int min, int max, int current)
{
    char buf[32], *end;
    long v;
    while (1) {
        printf("%s（%d 到 %d，目前 %d）：", prompt, min, max, current);
        if (!read_line(buf, sizeof buf) || buf[0] == '\n') return current;
        v = strtol(buf, &end, 10);
        if (end != buf && (*end == '\n' || *end == '\0') && v >= min && v <= max)
            return (int)v;
        printf("輸入不正確，請再試一次。\n");
    }
}

static void edit_settings(Settings *s)
{
    s->interval_ms = ask_int("間隔毫秒", MIN_INTERVAL_MS, MAX_INTERVAL_MS, s->interval_ms);
    s->button = ask_int("按鍵 0=左鍵 1=右鍵", 0, 1, s->button);
    s->count = ask_int("總共點幾下", 1, MAX_CLICKS, s->count);
    s->double_click = ask_int("雙擊模式 0=否 1=是", 0, 1, s->double_click);
    s->double_click_gap_ms = ask_int("雙擊間隔毫秒", MIN_INTERVAL_MS, MAX_INTERVAL_MS, s->double_click_gap_ms);
}

static void click_mode(const Settings *s)
{
    printf("\n把滑鼠移到要點的位置。\n");
    printf("F6 開始/停止　F8 回主選單\n");
    fflush(stdout);

    key_pressed(VK_F6);     /* 先讀一次，忽略進來之前按的 */
    key_pressed(VK_F8);
    while (!key_pressed(VK_F8)) {
        if (key_pressed(VK_F6)) {
            int n;
            printf("開始連點……\n");
            fflush(stdout);
            n = clicker_run(s);
            printf("停止，共點了 %d 下。F6 再來一次，F8 回主選單\n", n);
            fflush(stdout);
        }
        Sleep(10);
    }
    FlushConsoleInputBuffer(GetStdHandle(STD_INPUT_HANDLE));
}

/* 倒數 3 秒後捕捉滑鼠位置；回傳 1＝成功捕捉，0＝按 F8 取消。
   倒數期間按 F6 只同步狀態、不影響。 */
static int capture_position(POINT *p)
{
    int i;

    key_pressed(VK_F6);     /* 先讀一次，忽略進來之前按的 */
    key_pressed(VK_F8);

    printf("\n把滑鼠移到要點的位置，3 秒後捕捉（F8 取消）。\n");
    fflush(stdout);

    for (i = 3; i > 0; i--) {
        DWORD start = GetTickCount();
        printf("%d…\r", i);
        fflush(stdout);
        while (GetTickCount() - start < 1000) {
            if (key_pressed(VK_F8)) {
                printf("\n已取消，沒有捕捉位置。\n");
                fflush(stdout);
                return 0;
            }
            key_pressed(VK_F6);
            Sleep(10);
        }
    }

    GetCursorPos(p);
    printf("\n已捕捉位置 (%ld, %ld)\n", p->x, p->y);
    fflush(stdout);
    return 1;
}

/* 切換標記視窗模式，避免點擊被標記擋住：
   開始點擊 → 穿透模式（點擊落到後面的視窗）；
   停止點擊 → 拖曳模式（方便拖曳標記重新定位）。
   使用者仍然可以用 F9 手動切換。 */
static void sync_marker_for_click(int start)
{
    if (!marker_ready()) return;
    if (start && marker_mode() == MARKER_MODE_DRAG) {
        marker_set_through(1);
        printf("（標記自動切到穿透模式：點擊會落到標記後面的視窗）\n");
    } else if (!start && marker_mode() == MARKER_MODE_THROUGH) {
        marker_set_through(0);
        printf("（標記自動回到拖曳模式：可拖曳標記重新定位）\n");
    }
    fflush(stdout);
}

/* 捕捉到位置後，把標記視窗移過去，讓「看得見的標記」與
   「點擊座標」一致，避免兩者不同步造成點錯位置 */
static void sync_marker_to_point(const POINT *p)
{
    if (marker_ready())
        marker_move_to(p->x, p->y);
}

/* 固定位置連點：先捕捉滑鼠位置，之後都點在同一個位置，
   滑鼠移開也不影響。F6 開／關（可反覆開關），F7 重新選擇位置，F8 回主選單。
   次數無限，手動關；間隔與按鍵沿用 [1] 的設定。 */
static void fixed_click_mode(const Settings *s)
{
    POINT p;
    int running = 0;    /* 1 = 正在點擊 */
    int total = 0;      /* 累計點了多少下 */
    DWORD last_status;

    if (!capture_position(&p)) {
        FlushConsoleInputBuffer(GetStdHandle(STD_INPUT_HANDLE));
        return;
    }
    sync_marker_to_point(&p);   /* 標記移到捕捉位置，兩者保持一致 */
    printf("F6 開／關　F7 重選位置　F9 標記視窗穿透／拖曳　F8 回主選單\n");
    if (marker_ready()) {
        printf("標記視窗已啟動：拖曳它就會帶著點擊位置走；\n");
        printf("按 F6 開始時會自動切成穿透模式，點擊才不會被標記擋住。\n");
    } else {
        printf("（警告：標記視窗啟動失敗，改用捕捉到的位置）\n");
    }
    fflush(stdout);

    last_status = GetTickCount();

    while (1) {
        if (key_pressed(VK_F8)) break;

        /* F9：切換標記視窗「拖曳／穿透」模式 */
        if (key_pressed(VK_F9)) {
            int through = (marker_mode() == MARKER_MODE_THROUGH);
            marker_set_through(!through);
            printf("標記視窗：%s\n",
                   through ? "拖曳模式（按住可以拖著走）"
                           : "穿透模式（點擊會落到後面的視窗）");
            if (through && running)
                printf("警告：拖曳模式下，標記會擋住正在進行的點擊。\n");
            fflush(stdout);
        }

        /* 標記視窗優先於最初捕捉的位置：每圈對齊標記中心，
           拖曳標記就等於帶著點擊位置走 */
        if (marker_ready()) {
            int mx, my;
            if (marker_pos(&mx, &my) && (mx != p.x || my != p.y)) {
                p.x = mx;
                p.y = my;
            }
        }

        /* F7：關閉中才能重選位置；點擊中先提示，避免和 SetCursorPos 打架 */
        if (key_pressed(VK_F7)) {
            if (running) {
                printf("點擊中無法重選位置，請先按 F6 關閉。\n");
                fflush(stdout);
            } else if (capture_position(&p)) {
                sync_marker_to_point(&p);   /* 標記也跟著移到新位置 */
                printf("F6 開／關　F7 重選位置　F9 標記視窗穿透／拖曳　F8 回主選單\n");
                fflush(stdout);
            }
        }

        if (key_pressed(VK_F6)) {
            running = !running;
            sync_marker_for_click(running);  /* 開始→穿透、停止→拖曳 */
            if (running) {
                printf("狀態：點擊中 (%ld, %ld)，%s、間隔 %d 毫秒\n", p.x, p.y,
                       s->button == BUTTON_RIGHT ? "右鍵" : "左鍵",
                       s->interval_ms);
            } else {
                printf("狀態：關閉中，累計已點 %d 下\n", total);
            }
            fflush(stdout);
        }

        if (!running) {
            Sleep(10);
            continue;
        }

        /* 在固定位置點一下 */
        SetCursorPos(p.x, p.y);
        click_once(s->button);
        total++;

        /* 等間隔；等待期間照樣回應 F6（關）與 F8（離開） */
        {
            DWORD start = GetTickCount();
            int quit = 0;
            while (GetTickCount() - start < (DWORD)s->interval_ms) {
                if (key_pressed(VK_F8)) { quit = 1; break; }
                if (key_pressed(VK_F6)) { running = 0; quit = 2; break; }
                Sleep(1);
            }
            if (quit == 1) break;
            if (quit == 2) {
                sync_marker_for_click(0);    /* 停止→拖曳，方便重新定位 */
                printf("狀態：關閉中，累計已點 %d 下\n", total);
                fflush(stdout);
            }
        }

        /* 每秒顯示一次位置與累計，讓使用者知道點在哪、點多少了 */
        if (GetTickCount() - last_status >= 1000) {
            printf("位置 (%ld, %ld)  點擊中  累計 %d 下\n", p.x, p.y, total);
            fflush(stdout);
            last_status = GetTickCount();
        }
    }

    /* 離開固定模式：若標記還停在穿透模式，先切回拖曳模式，
       讓使用者回到主選單後仍然拖得動標記（不會被 F8 中斷遺漏） */
    sync_marker_for_click(0);

    printf("固定位置連點結束，共點了 %d 下（位置 %ld, %ld）。\n", total, p.x, p.y);
    fflush(stdout);
    FlushConsoleInputBuffer(GetStdHandle(STD_INPUT_HANDLE));
}

static void show_menu(const Settings *s)
{
    /* TODO(組長)：改成你們自己的名稱和畫面 */
    printf("\n===== 滑鼠自動化小幫手 =====\n");
    printf("[1] 連點設定：間隔 %d 毫秒、%s、%d 下\n", s->interval_ms,
           s->button == BUTTON_RIGHT ? "右鍵" : "左鍵", s->count);
    printf("[2] 開始連點模式\n");
    printf("[3] 錄製滑鼠動作\n");
    printf("[4] 重播\n");
    printf("[5] 存檔\n");
    printf("[6] 讀檔\n");
    printf("[7] 固定位置連點\n");
    printf("[q] 離開\n");
    printf("請選擇：");
}

int main(void)
{
    Settings s = {100, BUTTON_LEFT, 50, 0, 100};
    char buf[16];

    SetConsoleOutputCP(CP_UTF8);    /* 讓中文正常顯示 */

    /* 螢幕縮放時，滑鼠座標才會準。TDM gcc 的 libuser32 沒有
       SetProcessDPIAware 這個符號，直接呼叫會連結失敗，
       所以在執行期用 GetProcAddress 動態取得。 */
    {
        typedef BOOL (WINAPI *fn_t)(void);
        HMODULE h = LoadLibrary("user32.dll");
        fn_t f = h ? (fn_t)(void *)GetProcAddress(h, "SetProcessDPIAware") : NULL;
        if (f) f();
    }

    marker_init();   /* 啟動標記視窗（永遠在最上層的小方塊） */

    while (1) {
        show_menu(&s);
        if (!read_line(buf, sizeof buf)) break;
        switch (buf[0]) {
        case '1': edit_settings(&s); break;
        case '2': click_mode(&s);    break;
        case '3': recorder_record(); break;
        case '4': recorder_play();   break;
        case '5': recorder_save();   break;
        case '6': recorder_load();   break;
        case '7': fixed_click_mode(&s); break;
        case 'q':
        case 'Q': marker_shutdown(); return 0;
        default:  printf("沒有這個選項。\n"); break;
        }
    }
    marker_shutdown();
    return 0;
}
