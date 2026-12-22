/* recorder.c - 錄製、重播、存檔（組員 B） */
#include <stdio.h>
#include <limits.h>
#include <stdlib.h>
#include <errno.h>
#include <ctype.h>
#include <windows.h>
#include "app.h"

#define MAX_EVENTS 1000
#define MOVE_SAMPLE_MS 16
#define FORMAT_DRAG (-2)

enum { EVENT_CLICK, EVENT_DOWN, EVENT_MOVE, EVENT_UP };

typedef struct {
    int x, y;        /* 點擊時的螢幕座標 */
    int button;      /* BUTTON_LEFT 或 BUTTON_RIGHT */
    int delay_ms;    /* 第一筆從開始錄製算起，其餘從上一次點擊算起 */
    int type;        /* 舊版點擊，或按下、拖曳移動、放開 */
} ClickEvent;

/* 移動只在錄製中的按鍵被按住時取樣，不錄鍵盤或一般游標移動。 */
static ClickEvent events[MAX_EVENTS];
static int event_count = 0;

static int append_event(int type, int button, POINT point, ULONGLONG *previous)
{
    ULONGLONG now = GetTickCount64();
    ULONGLONG delay = now - *previous;
    ClickEvent *event;

    if (event_count >= MAX_EVENTS || delay > (ULONGLONG)INT_MAX) return 0;
    event = &events[event_count++];
    event->x = point.x;
    event->y = point.y;
    event->button = button;
    event->delay_ms = (int)delay;
    event->type = type;
    *previous = now;
    return 1;
}

void recorder_record(void)
{
    ULONGLONG previous_time, last_move;
    int held[2] = {0, 0};
    int ignored[2];
    POINT position = {0, 0}, last_position = {0, 0};
    int button;

    /* 每次錄製重新開始；先同步按鍵狀態，忽略進入前就按住的鍵。 */
    event_count = 0;
    key_pressed(VK_LBUTTON);
    key_pressed(VK_RBUTTON);
    key_pressed(VK_F6);
    key_pressed(VK_F8);
    for (button = 0; button < 2; button++)
        ignored[button] = (GetAsyncKeyState(button == 0 ? VK_LBUTTON : VK_RBUTTON)
                           & 0x8000) != 0;

    printf("開始錄製滑鼠點擊與拖曳，F6 結束，F8 緊急停止（最多 %d 筆事件）。\n",
           MAX_EVENTS);
    fflush(stdout);
    previous_time = GetTickCount64();
    last_move = previous_time;

    while (event_count < MAX_EVENTS) {
        if (key_pressed(VK_F6) || key_pressed(VK_F8)) break;
        if (!GetCursorPos(&position)) {
            printf("無法取得滑鼠位置，已停止錄製。\n");
            break;
        }

        /* 固定保留兩筆空間，停止或滿額時仍能補齊左右鍵放開。 */
        if (event_count >= MAX_EVENTS - 2) {
            printf("已達錄製容量，停止並補齊放開事件。\n");
            break;
        }
        for (button = BUTTON_LEFT; button <= BUTTON_RIGHT; button++) {
            int vk = button == BUTTON_LEFT ? VK_LBUTTON : VK_RBUTTON;
            int down = (GetAsyncKeyState(vk) & 0x8000) != 0;
            if (ignored[button]) {
                if (!down) ignored[button] = 0;
                continue;
            }
            if (down == held[button]) continue;
            if (event_count >= MAX_EVENTS - 2) goto finished;
            if (!append_event(down ? EVENT_DOWN : EVENT_UP, button,
                              position, &previous_time)) {
                printf("錄製間隔過長，已停止錄製。\n");
                goto finished;
            }
            held[button] = down;
            last_position = position;
        }
        if ((held[0] || held[1]) &&
            event_count < MAX_EVENTS - 2 &&
            (position.x != last_position.x || position.y != last_position.y) &&
            GetTickCount64() - last_move >= MOVE_SAMPLE_MS) {
            if (!append_event(EVENT_MOVE, 0, position, &previous_time)) break;
            last_position = position;
            last_move = previous_time;
        }
        Sleep(1);  /* 避免迴圈持續佔滿 CPU */
    }

finished:
    for (button = 0; button < 2; button++) {
        if (held[button]) {
            /* 超長間隔也必須留下成對放開；終止時不額外等待。 */
            ULONGLONG now = GetTickCount64();
            if (!append_event(EVENT_UP, button, last_position, &previous_time))
                append_event(EVENT_UP, button, last_position, &now);
        }
    }
    printf("錄製結束，共 %d 筆滑鼠事件（含按下、拖曳與放開）。\n", event_count);
    fflush(stdout);
}

static int send_button(int button, int down)
{
    INPUT input = {0};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = button == BUTTON_LEFT
        ? (down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP)
        : (down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP);
    return SendInput(1, &input, sizeof input) == 1;
}

/* 以真正的滑鼠移動輸入移到 (x, y)。只用 SetCursorPos 的話，小畫家等讀取
   實際滑鼠輸入的程式看不到按住時的移動，彎曲的拖曳會變成起點到終點的直線。 */
static int move_to(int x, int y)
{
    INPUT input = {0};
    int left = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int height = GetSystemMetrics(SM_CYVIRTUALSCREEN);

    if (width > 1 && height > 1) {
        input.type = INPUT_MOUSE;
        input.mi.dx = (LONG)(((LONGLONG)(x - left) * 65535 + (width - 1) / 2) / (width - 1));
        input.mi.dy = (LONG)(((LONGLONG)(y - top) * 65535 + (height - 1) / 2) / (height - 1));
        input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        if (SendInput(1, &input, sizeof input) != 1) return 0;
    }
    /* 換算可能差 1 像素，再校正到錄製時的精確座標。 */
    return SetCursorPos(x, y) != 0;
}

void recorder_play(void)
{
    int i, seconds;
    int done = 0;
    int held[2] = {0, 0};

    if (event_count == 0) {
        printf("目前沒有滑鼠紀錄，請先錄製。\n");
        return;
    }

    /* 同步按鍵狀態，後續由 wait_ms 偵測新按下的停止鍵。 */
    key_pressed(VK_F6);
    key_pressed(VK_F8);
    printf("準備重播 %d 筆滑鼠事件，請切換到目標視窗。F6 或 F8 可停止。\n",
           event_count);

    /* 倒數也使用可中斷的等待，不能直接 Sleep(3000)。 */
    for (seconds = 3; seconds > 0; seconds--) {
        printf("%d 秒……\n", seconds);
        fflush(stdout);
        if (wait_ms(1000)) goto stopped;
    }

    for (i = 0; i < event_count; i++) {
        /* 先還原時間差，再移動到錄製位置並點擊。 */
        if (wait_ms(events[i].delay_ms)) goto stopped;
        if (!move_to(events[i].x, events[i].y)) {
            printf("無法移動滑鼠，已停止重播，共執行 %d 筆。\n", done);
            fflush(stdout);
            goto cleanup;
        }
        if (key_pressed(VK_F6) || key_pressed(VK_F8)) goto stopped;
        if (events[i].type == EVENT_CLICK) {
            click_once(events[i].button);
        } else if (events[i].type == EVENT_DOWN || events[i].type == EVENT_UP) {
            int down = events[i].type == EVENT_DOWN;
            if (!send_button(events[i].button, down)) {
                printf("無法送出滑鼠事件，已停止重播，共執行 %d 筆。\n", done);
                goto cleanup;
            }
            held[events[i].button] = down;
        }
        done++;
    }

    printf("重播完成，共執行 %d 筆滑鼠事件。\n", done);
    fflush(stdout);
    goto cleanup;

stopped:
    printf("已中止重播，共執行 %d / %d 筆滑鼠事件。\n", done, event_count);
cleanup:
    /* 只放開本次重播送出的按鍵，正常、F8、移動／輸入失敗都走這裡。 */
    for (i = 0; i < 2; i++) {
        if (held[i] && !send_button(i, 0))
            printf("警告：無法放開滑鼠按鍵 %d，請手動按下再放開。\n", i);
    }
    fflush(stdout);
}

void recorder_save(void)
{
    FILE *file;
    char temp_path[MAX_PATH];
    int i;
    int write_failed = 0;

    /* 沒有紀錄時不開檔，避免清空先前已存好的 macro.rec。 */
    if (event_count == 0) {
        printf("目前沒有滑鼠紀錄，請先錄製再存檔。\n");
        return;
    }

    /* 在同一個資料夾建立獨立暫存檔，不先開啟或清空 macro.rec。 */
    if (GetTempFileNameA(".", "rec", 0, temp_path) == 0) {
        printf("無法建立存檔用暫存檔，原有 macro.rec 未變更（錯誤碼 %lu）。\n",
               (unsigned long)GetLastError());
        return;
    }
    file = fopen(temp_path, "w");
    if (file == NULL) {
        perror("無法開啟存檔用暫存檔，原有 macro.rec 未變更");
        DeleteFileA(temp_path);
        return;
    }

    /* -2 為新版格式；舊程式會拒絕而不把拖曳當作一般點擊。 */
    if (fprintf(file, "%d\n%d\n", FORMAT_DRAG, event_count) < 0) write_failed = 1;
    for (i = 0; i < event_count && !write_failed; i++) {
        if (fprintf(file, "%d %d %d %d %d\n",
                    events[i].x, events[i].y,
                    events[i].button, events[i].delay_ms, events[i].type) < 0)
            write_failed = 1;
    }

    /* fclose 會把緩衝區寫入檔案，也必須檢查是否成功。 */
    if (fclose(file) != 0) write_failed = 1;
    if (write_failed) {
        DeleteFileA(temp_path);
        printf("存檔失敗，原有 macro.rec 未變更，請重新存檔。\n");
    } else if (!MoveFileExA(temp_path, "macro.rec",
                            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD error = GetLastError();

        DeleteFileA(temp_path);
        printf("無法替換 macro.rec，原檔未變更（錯誤碼 %lu）。\n",
               (unsigned long)error);
    } else {
        /* 同一磁碟內以新檔替換舊檔；不先刪除舊檔。 */
        printf("已儲存 %d 筆滑鼠事件到 macro.rec（覆寫舊檔）。\n", event_count);
    }
    fflush(stdout);
}

/* 讀取一行中的整數；使用 strtol 檢查溢位，避免壞檔中的超大數字。 */
static int read_record_line(FILE *file, int *values, int count)
{
    char line[256], *cursor, *end;
    size_t length = 0;
    int i, ch;

    /* 逐位元組讀取，避免 NUL 被當成字串結尾而隱藏後面的壞資料。 */
    while ((ch = fgetc(file)) != EOF && ch != '\n') {
        if (ch == '\0' || length >= sizeof line - 1) return 0;
        line[length++] = (char)ch;
    }
    if (ferror(file) || (ch == EOF && length == 0)) return 0;
    line[length] = '\0';
    cursor = line;
    for (i = 0; i < count; i++) {
        long value;

        while (isspace((unsigned char)*cursor)) cursor++;
        errno = 0;
        value = strtol(cursor, &end, 10);
        if (end == cursor || errno == ERANGE || value < INT_MIN || value > INT_MAX)
            return 0;
        if (*end != '\0' && !isspace((unsigned char)*end)) return 0;
        values[i] = (int)value;
        cursor = end;
    }
    while (isspace((unsigned char)*cursor)) cursor++;
    return *cursor == '\0';
}

void recorder_load(void)
{
    FILE *file;
    ClickEvent loaded[MAX_EVENTS];
    int count, i, ch, version = 1;
    int held[2] = {0, 0};

    /* 二進位模式保留原始位元組，Windows 的 Ctrl+Z 也不能隱藏尾端資料。 */
    file = fopen("macro.rec", "rb");
    if (file == NULL) {
        perror("無法開啟 macro.rec 讀檔");
        return;
    }

    /* 全部讀到暫存陣列，失敗時保留原本的紀錄。 */
    if (!read_record_line(file, &count, 1)) goto invalid_file;
    if (count == FORMAT_DRAG) {
        version = 2;
        if (!read_record_line(file, &count, 1)) goto invalid_file;
    }
    if (count < 0 || count > MAX_EVENTS)
        goto invalid_file;

    for (i = 0; i < count; i++) {
        int fields[5] = {0};

        if (!read_record_line(file, fields, version == 2 ? 5 : 4)) goto invalid_file;
        if (fields[2] != BUTTON_LEFT && fields[2] != BUTTON_RIGHT)
            goto invalid_file;
        if (fields[3] < 0) goto invalid_file;
        if (fields[4] < EVENT_CLICK || fields[4] > EVENT_UP) goto invalid_file;
        /* 不接受重複按下、未按先放、懸空移動或檔尾仍按住。 */
        switch (fields[4]) {
        case EVENT_CLICK:
            if (held[0] || held[1]) goto invalid_file;
            break;
        case EVENT_DOWN:
            if (held[fields[2]]) goto invalid_file;
            held[fields[2]] = 1;
            break;
        case EVENT_MOVE:
            if ((!held[0] && !held[1]) || fields[2] != 0) goto invalid_file;
            break;
        case EVENT_UP:
            if (!held[fields[2]]) goto invalid_file;
            held[fields[2]] = 0;
            break;
        }

        loaded[i].x = fields[0];
        loaded[i].y = fields[1];
        loaded[i].button = fields[2];
        loaded[i].delay_ms = fields[3];
        loaded[i].type = fields[4];
    }
    if (held[0] || held[1]) goto invalid_file;

    /* 宣告筆數以外只允許空白，避免忽略多出的資料。 */
    while ((ch = fgetc(file)) != EOF) {
        if (!isspace((unsigned char)ch)) goto invalid_file;
    }
    if (ferror(file)) goto invalid_file;
    if (fclose(file) != 0) {
        printf("關閉讀取檔案失敗，保留原有紀錄。\n");
        return;
    }

    for (i = 0; i < count; i++) events[i] = loaded[i];
    event_count = count;
    printf("已從 macro.rec 載入 %d 筆滑鼠事件。\n", event_count);
    fflush(stdout);
    return;

invalid_file:
    fclose(file);
    printf("macro.rec 格式錯誤或讀取失敗，保留原有紀錄。\n");
    fflush(stdout);
}
