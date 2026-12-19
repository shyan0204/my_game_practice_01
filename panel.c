/* 獨立的 Windows 面板入口；編譯時不包含 main.c 或 hotkey.c。 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>
#include <errno.h>
#include <io.h>
#include <fcntl.h>
#include <process.h>
#include "app.h"
#include "marker.h"

#define WINDOW_CLASS L"AutoMousePanel"
#define MSG_LOG (WM_APP + 1)
#define MSG_DONE (WM_APP + 2)
#define MSG_STARTED (WM_APP + 3)
#define MSG_CAPTURED (WM_APP + 4)
#define COLOR_BG RGB(244, 246, 250)
#define COLOR_INK RGB(26, 38, 59)
#define COLOR_MUTED RGB(99, 112, 134)
#define COLOR_BLUE RGB(35, 99, 235)
#define COLOR_WARN RGB(180, 83, 9)
#define COLOR_FIELD_LINE RGB(200, 209, 224)

enum { ID_INTERVAL = 101, ID_COUNT, ID_BUTTON, ID_CLICK,
       ID_RECORD, ID_PLAY, ID_SAVE, ID_LOAD, ID_STOP, ID_CLEAR,
       ID_DOUBLE, ID_GAP, ID_MODE, ID_CAPTURE, ID_MARKER };
enum { JOB_CLICK = 1, JOB_RECORD, JOB_PLAY, JOB_SAVE, JOB_LOAD, JOB_CAPTURE };
enum { POSITION_CURSOR, POSITION_FIXED, POSITION_MARKER };

typedef struct {
    HWND window;
    int job;
    Settings settings;
    int position_mode;
    POINT target;
} Work;

static HWND main_window, interval_edit, count_edit, button_combo, gap_edit;
static HWND status_text, elapsed_text, log_edit, shortcut_text;
static HWND mode_combo, mode_label, target_text;
static HWND labels[7];
static HFONT font_body, font_small, font_title, font_heading, font_clock;
static HBRUSH brush_white, brush_bg;
static HANDLE work_thread, log_thread;
static int log_read_fd = -1;
static int dpi = 96, busy, active_job, close_when_done;
static int f6_registered, f8_registered, hotkey_warning;
static int f7_registered, f9_registered, fixed_valid, active_position;
static POINT fixed_target;
static int edit_text_height;
/* 數字輸入框的外框位置（以 96 DPI 為準）：x、y、寬、高。 */
static const int field_box[3][4] = {
    {44, 207, 144, 38}, {200, 207, 140, 38}, {200, 288, 140, 38}
};
static ULONGLONG started_at;
static volatile LONG stop_requested;

static int position_mode(void)
{
    return (int)SendMessageW(mode_combo, CB_GETCURSEL, 0, 0);
}

static int stoppable_job(int job)
{
    return job == JOB_CLICK || job == JOB_RECORD || job == JOB_PLAY || job == JOB_CAPTURE;
}

static int px(int value) { return MulDiv(value, dpi, 96); }

/* 面板版的快捷鍵介面：工作執行緒也能收到「停止」按鈕的通知。 */
int key_pressed(int vk)
{
    static int was_down[256];
    int down, pressed;

    if (vk < 0 || vk > 255) return 0;
    if ((vk == VK_F6 || vk == VK_F8) &&
        InterlockedCompareExchange(&stop_requested, 0, 0)) return 1;
    down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    pressed = down && !was_down[vk];
    was_down[vk] = down;
    return pressed;
}

int wait_ms(int ms)
{
    ULONGLONG start = GetTickCount64();

    do {
        if (key_pressed(VK_F6) || key_pressed(VK_F8)) return 1;
        Sleep(1);
    } while (GetTickCount64() - start < (ULONGLONG)(ms > 0 ? ms : 0));
    return 0;
}

static int parse_number(const wchar_t *text, int low, int high, int *result)
{
    wchar_t *end;
    long value;

    errno = 0;
    value = wcstol(text, &end, 10);
    if (end == text || errno == ERANGE) return 0;
    while (iswspace(*end)) end++;
    if (*end || value < low || value > high) return 0;
    *result = (int)value;
    return 1;
}

static void post_line(const char *line, size_t length)
{
    char *copy;

    if (!length) return;
    copy = malloc(length + 1);
    if (!copy) return;
    memcpy(copy, line, length);
    copy[length] = '\0';
    if (!PostMessageW(main_window, MSG_LOG, 0, (LPARAM)copy)) free(copy);
}

static unsigned __stdcall read_log(void *unused)
{
    char chunk[256], line[2048];
    size_t length = 0;
    int received, i;
    (void)unused;

    while ((received = _read(log_read_fd, chunk, sizeof chunk)) > 0) {
        for (i = 0; i < received; i++) {
            if (chunk[i] == '\r') continue;
            if (chunk[i] == '\n') {
                post_line(line, length);
                length = 0;
            } else {
                if (length == sizeof line - 1) {
                    post_line(line, length);
                    length = 0;
                }
                line[length++] = chunk[i];
            }
        }
    }
    post_line(line, length);
    _close(log_read_fd);
    return 0;
}

static int connect_log(void)
{
    int descriptors[2];
    uintptr_t thread;

    if (_pipe(descriptors, 4096, _O_BINARY | _O_NOINHERIT) != 0) return 0;
    if (!_wfreopen(L"NUL", L"w", stdout) ||
        !_wfreopen(L"NUL", L"w", stderr)) {
        _close(descriptors[0]);
        _close(descriptors[1]);
        return 0;
    }
    if (_dup2(descriptors[1], _fileno(stdout)) != 0 ||
        _dup2(descriptors[1], _fileno(stderr)) != 0) {
        _close(descriptors[0]);
        _close(descriptors[1]);
        return 0;
    }
    _close(descriptors[1]);
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    log_read_fd = descriptors[0];
    thread = _beginthreadex(NULL, 0, read_log, NULL, 0, NULL);
    if (!thread) {
        _close(log_read_fd);
        return 0;
    }
    log_thread = (HANDLE)thread;
    return 1;
}

static unsigned __stdcall run_work(void *argument)
{
    Work work = *(Work *)argument;
    int seconds;
    free(argument);

    if (work.job == JOB_CLICK || work.job == JOB_RECORD || work.job == JOB_CAPTURE) {
        for (seconds = 3; seconds > 0; seconds--) {
            printf("%d 秒後開始，請切換到目標視窗……\n", seconds);
            if (wait_ms(1000)) {
                printf("已取消開始，沒有執行操作。\n");
                goto finished;
            }
        }
    }
    if (InterlockedCompareExchange(&stop_requested, 0, 0)) goto finished;
    if (work.job == JOB_CAPTURE ||
        (work.job == JOB_CLICK && work.position_mode == POSITION_FIXED && !fixed_valid)) {
        if (!GetCursorPos(&work.target)) {
            printf("無法捕捉滑鼠位置，未執行點擊。\n");
            goto finished;
        }
        if (work.position_mode == POSITION_MARKER &&
            !marker_move_to(work.target.x, work.target.y)) {
            printf("標記移動失敗，保留原來位置。\n");
            goto finished;
        }
        PostMessageW(work.window, MSG_CAPTURED,
            (WPARAM)(INT_PTR)work.target.x, (LPARAM)(INT_PTR)work.target.y);
        printf("已捕捉固定位置 (%ld, %ld)。\n", work.target.x, work.target.y);
        if (work.job == JOB_CAPTURE) goto finished;
    }
    PostMessageW(work.window, MSG_STARTED, (WPARAM)work.job, 0);

    switch (work.job) {
    case JOB_CLICK: {
        if (work.position_mode == POSITION_CURSOR) {
            int done = clicker_run(&work.settings);
            printf("連點結束，共完成 %d 次（%s模式）。\n", done,
                   work.settings.double_click ? "雙擊" : "單擊");
        } else {
            unsigned long long done = 0;
            int x = work.target.x, y = work.target.y;
            ULONGLONG start = GetTickCount64();
            if (work.position_mode == POSITION_MARKER &&
                (!marker_pos(&x, &y) || !marker_set_mode_checked(1))) {
                printf("標記視窗尚未就緒或無法穿透，未執行點擊。\n");
                marker_set_through(0);
                break;
            }
            printf("固定位置連點 (%d, %d)：F6／F8 停止，無限次單擊。\n", x, y);
            while (!key_pressed(VK_F6) && !key_pressed(VK_F8)) {
                if (!SetCursorPos(x, y)) {
                    printf("無法移動至目標位置，已停止。\n");
                    break;
                }
                if (key_pressed(VK_F6) || key_pressed(VK_F8)) break;
                click_once(work.settings.button);
                done++;
                if (wait_ms(work.settings.interval_ms)) break;
            }
            if (work.position_mode == POSITION_MARKER) marker_set_through(0);
            printf("固定位置連點結束，共 %llu 下，花費 %llu 毫秒。\n",
                done, GetTickCount64() - start);
        }
        break;
    }
    case JOB_RECORD: recorder_record(); break;
    case JOB_PLAY: recorder_play(); break;
    case JOB_SAVE: recorder_save(); break;
    case JOB_LOAD: recorder_load(); break;
    }

finished:
    PostMessageW(work.window, MSG_DONE, 0, 0);
    return 0;
}

static HWND control(HWND parent, const wchar_t *kind, const wchar_t *text,
                    DWORD style, int id, HFONT font)
{
    HWND result = CreateWindowExW(0, kind, text, WS_CHILD | WS_VISIBLE | style,
                                  0, 0, 0, 0, parent,
                                  (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    if (result) SendMessageW(result, WM_SETFONT, (WPARAM)font, TRUE);
    return result;
}

static void place(HWND item, int x, int y, int width, int height)
{
    MoveWindow(item, px(x), px(y), px(width), px(height), TRUE);
}

static void field_rect(int index, RECT *area)
{
    const int *box = field_box[index];
    SetRect(area, px(box[0]), px(box[1]), px(box[0] + box[2]), px(box[1] + box[3]));
}

/* 輸入框本身不畫邊框，放在父視窗畫的圓角框中央，讓數字垂直置中。 */
static void place_field(HWND edit, int index)
{
    RECT box;
    int inset = px(12), height = edit_text_height;
    int box_height;

    field_rect(index, &box);
    box_height = box.bottom - box.top;
    if (height > box_height - px(4)) height = box_height - px(4);
    MoveWindow(edit, box.left + inset, box.top + (box_height - height) / 2,
               box.right - box.left - inset * 2, height, TRUE);
}

static void layout(HWND window)
{
    RECT client;
    int width, height, right_width, half;

    GetClientRect(window, &client);
    width = MulDiv(client.right, 96, dpi);
    height = MulDiv(client.bottom, 96, dpi);
    right_width = width - 440;
    half = (right_width - 12) / 2;

    place(labels[0], 44, 178, 144, 24);
    place(labels[1], 200, 178, 140, 24);
    place_field(interval_edit, 0);
    place_field(count_edit, 1);
    place(labels[2], 44, 260, 144, 24);
    place(button_combo, 44, 288, 144, 160);
    place(GetDlgItem(window, ID_DOUBLE), 216, 133, 124, 28);
    place(labels[6], 200, 260, 140, 24);
    place_field(gap_edit, 2);
    place(GetDlgItem(window, ID_CLICK), 44, 338, 296, 38);
    place(mode_label, 44, 380, 296, 20);
    place(mode_combo, 44, 404, 296, 150);
    place(GetDlgItem(window, ID_CAPTURE), 396, 370, half, 34);
    place(GetDlgItem(window, ID_MARKER), 408 + half, 370, half, 34);
    place(target_text, 396, 412, right_width, 30);
    place(GetDlgItem(window, ID_RECORD), 396, 204, half, 42);
    place(GetDlgItem(window, ID_PLAY), 408 + half, 204, half, 42);
    place(GetDlgItem(window, ID_SAVE), 396, 260, half, 38);
    place(GetDlgItem(window, ID_LOAD), 408 + half, 260, half, 38);
    place(labels[3], 396, 163, right_width, 30);
    place(labels[4], 396, 316, right_width, 48);
    place(status_text, 44, 492, width - 420, 38);
    place(elapsed_text, width - 328, 493, 116, 36);
    place(GetDlgItem(window, ID_STOP), width - 194, 490, 150, 42);
    place(GetDlgItem(window, ID_CLEAR), width - 156, 584, 112, 30);
    place(labels[5], 44, 583, 240, 32);
    place(log_edit, 44, 626, width - 88, height - 688);
    place(shortcut_text, 24, height - 30, width - 48, 24);
    InvalidateRect(window, NULL, TRUE);
}

static void refresh_position_controls(void)
{
    int mode = position_mode();
    int cursor = mode == POSITION_CURSOR;
    EnableWindow(count_edit, !busy && cursor);
    EnableWindow(GetDlgItem(main_window, ID_DOUBLE), !busy && cursor);
    EnableWindow(gap_edit, !busy && cursor &&
        SendMessageW(GetDlgItem(main_window, ID_DOUBLE), BM_GETCHECK, 0, 0) == BST_CHECKED);
    EnableWindow(GetDlgItem(main_window, ID_CAPTURE), !busy && !cursor);
    EnableWindow(GetDlgItem(main_window, ID_MARKER), mode == POSITION_MARKER &&
        (!busy || (active_job == JOB_CLICK && active_position == POSITION_MARKER)));
    SetWindowTextW(mode_label, cursor ? L"連點位置" : L"連點位置（無限次單擊，F8 停止）");
}

static void refresh_target_text(void)
{
    wchar_t text[128];
    int mode = position_mode(), x, y;
    if (mode == POSITION_MARKER && marker_pos(&x, &y))
        swprintf(text, 128, L"標記中心 (%d, %d) · %ls", x, y,
            marker_mode() == MARKER_MODE_THROUGH ? L"穿透" : L"可拖曳");
    else if (mode == POSITION_FIXED && fixed_valid)
        swprintf(text, 128, L"固定座標 (%ld, %ld) · F7 重選", fixed_target.x, fixed_target.y);
    else if (mode == POSITION_FIXED)
        wcscpy(text, L"尚未定位；開始或 F7 倒數 3 秒捕捉");
    else if (mode == POSITION_MARKER)
        wcscpy(text, L"標記視窗不可用，請重新選取模式");
    else wcscpy(text, L"一般連點跟隨目前游標位置");
    SetWindowTextW(target_text, text);
}

static void change_position_mode(void)
{
    if (position_mode() == POSITION_MARKER) {
        marker_init();
        if (!marker_ready()) printf("無法建立標記視窗，請使用固定座標模式。\n");
        else {
            marker_set_through(0);
            marker_show(1);
        }
    } else if (marker_ready()) marker_show(0);
    refresh_position_controls();
    refresh_target_text();
    InvalidateRect(main_window, NULL, FALSE);
}

static void set_busy(int value)
{
    int ids[] = { ID_INTERVAL, ID_COUNT, ID_BUTTON, ID_DOUBLE, ID_GAP, ID_CLICK,
                  ID_RECORD, ID_PLAY, ID_SAVE, ID_LOAD, ID_MODE };
    size_t i;
    busy = value;
    for (i = 0; i < sizeof ids / sizeof ids[0]; i++)
        EnableWindow(GetDlgItem(main_window, ids[i]), !value);
    EnableWindow(gap_edit, !value &&
        SendMessageW(GetDlgItem(main_window, ID_DOUBLE), BM_GETCHECK, 0, 0) == BST_CHECKED);
    EnableWindow(GetDlgItem(main_window, ID_STOP),
                 value && stoppable_job(active_job));
    refresh_position_controls();
    InvalidateRect(main_window, NULL, FALSE);
    /* 狀態與計時文字的顏色依忙碌狀態而定，需要一起重畫。 */
    InvalidateRect(status_text, NULL, TRUE);
    InvalidateRect(elapsed_text, NULL, TRUE);
}

static void request_stop(void)
{
    if (!busy || !stoppable_job(active_job)) return;
    InterlockedExchange(&stop_requested, 1);
    SetWindowTextW(status_text, L"正在停止，請稍候……");
    EnableWindow(GetDlgItem(main_window, ID_STOP), FALSE);
}

static void toggle_marker_mode(void)
{
    if (position_mode() != POSITION_MARKER || !marker_ready()) return;
    if (busy && (active_job != JOB_CLICK || active_position != POSITION_MARKER)) return;
    if (busy) {
        /* 先通知工作執行緒停止，結束前維持穿透，避免攔到最後一擊。 */
        request_stop();
        printf("先停止標記連點，結束後恢復拖曳模式。\n");
    } else {
        int through = marker_mode() != MARKER_MODE_THROUGH;
        if (!marker_set_mode_checked(through)) printf("無法切換標記模式。\n");
        refresh_target_text();
    }
}

static void start_work(int job)
{
    Work *work;
    wchar_t text[32];
    Settings settings = {100, BUTTON_LEFT, 50, 0, 100};
    uintptr_t thread;

    if (busy) return;
    if (job == JOB_CLICK) {
        GetWindowTextW(interval_edit, text, 32);
        if (!parse_number(text, MIN_INTERVAL_MS, MAX_INTERVAL_MS, &settings.interval_ms)) {
            MessageBoxW(main_window, L"點擊間隔請輸入 20～60000 毫秒。", L"請檢查設定", MB_OK | MB_ICONINFORMATION);
            SetFocus(interval_edit);
            return;
        }
        GetWindowTextW(count_edit, text, 32);
        if (position_mode() == POSITION_CURSOR &&
            !parse_number(text, 1, MAX_CLICKS, &settings.count)) {
            MessageBoxW(main_window, L"點擊次數請輸入 1～10000。", L"請檢查設定", MB_OK | MB_ICONINFORMATION);
            SetFocus(count_edit);
            return;
        }
        settings.button = (int)SendMessageW(button_combo, CB_GETCURSEL, 0, 0);
        if (settings.button != BUTTON_LEFT && settings.button != BUTTON_RIGHT) return;
        settings.double_click = position_mode() == POSITION_CURSOR &&
            SendMessageW(GetDlgItem(main_window, ID_DOUBLE),
                                             BM_GETCHECK, 0, 0) == BST_CHECKED;
        if (settings.double_click) {
            GetWindowTextW(gap_edit, text, 32);
            if (!parse_number(text, MIN_INTERVAL_MS, MAX_INTERVAL_MS, &settings.double_click_gap_ms)) {
                MessageBoxW(main_window, L"雙擊間隔請輸入 20～60000 毫秒。", L"請檢查設定", MB_OK | MB_ICONINFORMATION);
                SetFocus(gap_edit);
                return;
            }
        }
    }
    work = malloc(sizeof *work);
    if (!work) {
        MessageBoxW(main_window, L"記憶體不足，無法開始。", L"AutoMouse", MB_OK | MB_ICONERROR);
        return;
    }
    work->window = main_window;
    work->job = job;
    work->settings = settings;
    work->position_mode = position_mode();
    work->target = fixed_target;
    if (job == JOB_CLICK && work->position_mode == POSITION_MARKER && !marker_ready()) {
        free(work);
        MessageBoxW(main_window, L"標記視窗不可用，請重新選取標記模式。", L"AutoMouse", MB_OK | MB_ICONINFORMATION);
        return;
    }
    InterlockedExchange(&stop_requested, 0);
    /* 忽略啟動操作時仍按住的快捷鍵，避免 F6 一開始就取消倒數。 */
    key_pressed(VK_F6);
    key_pressed(VK_F8);
    active_job = job;
    active_position = work->position_mode;
    /* 標記不介入錄製、重播或倒數捕捉，避免擋住目標。 */
    if (marker_ready() && job != JOB_CLICK) marker_show(0);
    started_at = GetTickCount64();
    SetWindowTextW(elapsed_text, L"00:00");
    SetWindowTextW(status_text,
        job == JOB_PLAY ? L"準備重播（倒數 3 秒）" :
        job == JOB_SAVE ? L"正在儲存紀錄……" :
        job == JOB_LOAD ? L"正在讀取紀錄……" : L"準備開始（倒數 3 秒）");
    set_busy(1);
    printf("──────── %s ────────\n",
           job == JOB_CLICK ? "開始連點" : job == JOB_RECORD ? "錄製動作" :
           job == JOB_PLAY ? "重播動作" : job == JOB_SAVE ? "儲存紀錄" :
           job == JOB_LOAD ? "讀取紀錄" : "倒數捕捉位置");
    thread = _beginthreadex(NULL, 0, run_work, work, 0, NULL);
    if (!thread) {
        free(work);
        set_busy(0);
        change_position_mode();
        SetWindowTextW(status_text, L"無法啟動工作，請再試一次。");
        return;
    }
    work_thread = (HANDLE)thread;
}

static void append_log(const char *line)
{
    wchar_t text[2048];
    int length;

    if (!MultiByteToWideChar(CP_UTF8, 0, line, -1, text, 2048)) return;
    length = GetWindowTextLengthW(log_edit);
    if (length > 32000) {
        SetWindowTextW(log_edit, L"（以下保留最新的執行紀錄）\r\n");
        length = GetWindowTextLengthW(log_edit);
    }
    SendMessageW(log_edit, EM_SETSEL, (WPARAM)length, (LPARAM)length);
    SendMessageW(log_edit, EM_REPLACESEL, FALSE, (LPARAM)text);
    SendMessageW(log_edit, EM_REPLACESEL, FALSE, (LPARAM)L"\r\n");
    SendMessageW(log_edit, EM_SCROLLCARET, 0, 0);
}

static void draw_text(HDC dc, HFONT font, COLORREF color,
                      const wchar_t *text, int x, int y, int width, int height)
{
    RECT area = { px(x), px(y), px(x + width), px(y + height) };
    HFONT old = SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text, -1, &area, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, old);
}

static void card(HDC dc, int x, int y, int width, int height)
{
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(224, 230, 240));
    HGDIOBJ old_pen = SelectObject(dc, pen);
    HGDIOBJ old_brush = SelectObject(dc, brush_white);
    RoundRect(dc, px(x), px(y), px(x + width), px(y + height), px(18), px(18));
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    DeleteObject(pen);
}

static void draw_field(HDC dc, int index, HWND edit)
{
    RECT box;
    int focused = GetFocus() == edit;
    COLORREF line = focused ? COLOR_BLUE :
        IsWindowEnabled(edit) ? COLOR_FIELD_LINE : RGB(226, 231, 239);
    HPEN pen = CreatePen(PS_INSIDEFRAME, focused ? px(2) : 1, line);
    HGDIOBJ old_pen = SelectObject(dc, pen);
    HGDIOBJ old_brush = SelectObject(dc, brush_white);

    field_rect(index, &box);
    RoundRect(dc, box.left, box.top, box.right, box.bottom, px(10), px(10));
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    DeleteObject(pen);
}

static void paint_window(HWND window)
{
    PAINTSTRUCT paint;
    RECT area;
    HDC dc = BeginPaint(window, &paint);
    int width, height;
    GetClientRect(window, &area);
    FillRect(dc, &area, brush_bg);
    width = MulDiv(area.right, 96, dpi);
    height = MulDiv(area.bottom, 96, dpi);
    draw_text(dc, font_title, COLOR_INK, L"AutoMouse", 26, 16, 400, 42);
    draw_text(dc, font_body, COLOR_MUTED, L"滑鼠自動化工作台", 28, 62, 460, 26);
    draw_text(dc, font_small, COLOR_MUTED, L"本機離線  /  Windows", width - 218, 33, 194, 26);
    card(dc, 24, 112, 336, 344);
    card(dc, 376, 112, width - 400, 344);
    card(dc, 24, 472, width - 48, 82);
    card(dc, 24, 570, width - 48, height - 614);
    draw_field(dc, 0, interval_edit);
    draw_field(dc, 1, count_edit);
    draw_field(dc, 2, gap_edit);
    draw_text(dc, font_heading, COLOR_INK, L"連點設定", 44, 129, 290, 32);
    draw_text(dc, font_heading, COLOR_INK, L"滑鼠動作", 396, 129, width - 440, 32);
    EndPaint(window, &paint);
}

static void draw_button(const DRAWITEMSTRUCT *item)
{
    RECT area = item->rcItem;
    int disabled = (item->itemState & ODS_DISABLED) != 0;
    int pressed = (item->itemState & ODS_SELECTED) != 0;
    int primary = item->CtlID == ID_CLICK || item->CtlID == ID_RECORD;
    int danger = item->CtlID == ID_STOP;
    wchar_t text[80];
    COLORREF fill = disabled ? RGB(239, 242, 247) :
        danger ? (pressed ? RGB(165, 36, 51) : RGB(214, 54, 72)) :
        primary ? (pressed ? RGB(26, 73, 181) : COLOR_BLUE) :
        pressed ? RGB(224, 232, 250) : RGB(235, 241, 254);
    HBRUSH brush = CreateSolidBrush(fill);
    HGDIOBJ old_brush = SelectObject(item->hDC, brush);
    HGDIOBJ old_pen = SelectObject(item->hDC, GetStockObject(NULL_PEN));
    HFONT font = (HFONT)SendMessageW(item->hwndItem, WM_GETFONT, 0, 0);
    HFONT old_font = SelectObject(item->hDC, font ? font : font_body);

    RoundRect(item->hDC, area.left, area.top, area.right, area.bottom, px(10), px(10));
    GetWindowTextW(item->hwndItem, text, 80);
    SetBkMode(item->hDC, TRANSPARENT);
    SetTextColor(item->hDC, disabled ? RGB(157, 167, 183) :
                 (primary || danger) ? RGB(255, 255, 255) : COLOR_BLUE);
    DrawTextW(item->hDC, text, -1, &area, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    /* 以實線圓角外框標示鍵盤焦點，在藍色或紅色按鈕上也看得清楚。 */
    if ((item->itemState & ODS_FOCUS) && !(item->itemState & ODS_NOFOCUSRECT)) {
        HPEN ring = CreatePen(PS_INSIDEFRAME, px(2),
                              (primary || danger) ? RGB(255, 255, 255) : COLOR_BLUE);
        HGDIOBJ previous_pen = SelectObject(item->hDC, ring);
        HGDIOBJ previous_brush = SelectObject(item->hDC, GetStockObject(NULL_BRUSH));
        InflateRect(&area, -px(3), -px(3));
        RoundRect(item->hDC, area.left, area.top, area.right, area.bottom, px(8), px(8));
        SelectObject(item->hDC, previous_brush);
        SelectObject(item->hDC, previous_pen);
        DeleteObject(ring);
    }
    SelectObject(item->hDC, old_font);
    SelectObject(item->hDC, old_pen);
    SelectObject(item->hDC, old_brush);
    DeleteObject(brush);
}

static HFONT make_font(int size, int weight)
{
    return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft JhengHei UI");
}

static int measure_text_height(HWND window, HFONT font)
{
    TEXTMETRICW metrics;
    HDC dc = GetDC(window);
    int height = 0;

    if (dc) {
        HGDIOBJ old = SelectObject(dc, font);
        if (GetTextMetricsW(dc, &metrics)) height = metrics.tmHeight;
        SelectObject(dc, old);
        ReleaseDC(window, dc);
    }
    return height > 0 ? height : px(20);
}

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    switch (message) {
    case WM_CREATE:
        main_window = window;
        font_body = make_font(14, FW_NORMAL);
        font_small = make_font(12, FW_NORMAL);
        font_title = make_font(30, FW_BOLD);
        font_heading = make_font(18, FW_BOLD);
        font_clock = make_font(22, FW_BOLD);
        brush_white = CreateSolidBrush(RGB(255, 255, 255));
        brush_bg = CreateSolidBrush(COLOR_BG);
        edit_text_height = measure_text_height(window, font_body);
        /* 標籤緊接對應輸入框建立，方便螢幕閱讀器辨識欄位名稱。 */
        labels[0] = control(window, L"STATIC", L"間隔（毫秒）", 0, 0, font_small);
        interval_edit = control(window, L"EDIT", L"100", WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL, ID_INTERVAL, font_body);
        labels[1] = control(window, L"STATIC", L"點擊次數", 0, 0, font_small);
        count_edit = control(window, L"EDIT", L"50", WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL, ID_COUNT, font_body);
        SendMessageW(interval_edit, EM_LIMITTEXT, 9, 0);
        SendMessageW(count_edit, EM_LIMITTEXT, 9, 0);
        labels[2] = control(window, L"STATIC", L"滑鼠按鍵", 0, 0, font_small);
        button_combo = control(window, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, ID_BUTTON, font_body);
        SendMessageW(button_combo, CB_ADDSTRING, 0, (LPARAM)L"左鍵");
        SendMessageW(button_combo, CB_ADDSTRING, 0, (LPARAM)L"右鍵");
        SendMessageW(button_combo, CB_SETCURSEL, 0, 0);
        control(window, L"BUTTON", L"雙擊模式", BS_AUTOCHECKBOX | WS_TABSTOP, ID_DOUBLE, font_small);
        labels[6] = control(window, L"STATIC", L"雙擊間隔（毫秒）", 0, 0, font_small);
        gap_edit = control(window, L"EDIT", L"100", WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL, ID_GAP, font_body);
        SendMessageW(gap_edit, EM_LIMITTEXT, 9, 0);
        mode_label = control(window, L"STATIC", L"連點位置", 0, 0, font_small);
        mode_combo = control(window, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, ID_MODE, font_body);
        SendMessageW(mode_combo, CB_ADDSTRING, 0, (LPARAM)L"跟隨游標（依設定次數）");
        SendMessageW(mode_combo, CB_ADDSTRING, 0, (LPARAM)L"固定座標（倒數捕捉）");
        SendMessageW(mode_combo, CB_ADDSTRING, 0, (LPARAM)L"標記視窗（拖曳定位）");
        SendMessageW(mode_combo, CB_SETCURSEL, 0, 0);
        target_text = control(window, L"STATIC", L"一般連點跟隨目前游標位置", SS_CENTERIMAGE, 0, font_small);
        control(window, L"BUTTON", L"重選位置 F7", BS_OWNERDRAW | WS_TABSTOP, ID_CAPTURE, font_small);
        control(window, L"BUTTON", L"拖曳／穿透 F9", BS_OWNERDRAW | WS_TABSTOP, ID_MARKER, font_small);
        labels[3] = control(window, L"STATIC", L"記下點擊位置、按鍵與操作節奏", 0, 0, font_small);
        labels[4] = control(window, L"STATIC", L"錄製與重播開始前倒數 3 秒。\r\n可記錄點擊、按住與拖曳；不記錄鍵盤文字。", 0, 0, font_small);
        control(window, L"BUTTON", L"開始連點", BS_OWNERDRAW | WS_TABSTOP, ID_CLICK, font_body);
        control(window, L"BUTTON", L"錄製動作", BS_OWNERDRAW | WS_TABSTOP, ID_RECORD, font_body);
        control(window, L"BUTTON", L"重播動作", BS_OWNERDRAW | WS_TABSTOP, ID_PLAY, font_body);
        control(window, L"BUTTON", L"儲存紀錄", BS_OWNERDRAW | WS_TABSTOP, ID_SAVE, font_body);
        control(window, L"BUTTON", L"讀取紀錄", BS_OWNERDRAW | WS_TABSTOP, ID_LOAD, font_body);
        control(window, L"BUTTON", L"停止  F8", BS_OWNERDRAW | WS_TABSTOP, ID_STOP, font_body);
        control(window, L"BUTTON", L"清除紀錄", BS_OWNERDRAW | WS_TABSTOP, ID_CLEAR, font_small);
        status_text = control(window, L"STATIC", L"準備就緒", SS_CENTERIMAGE, 0, font_heading);
        elapsed_text = control(window, L"STATIC", L"00:00", SS_CENTERIMAGE | SS_RIGHT, 0, font_clock);
        labels[5] = control(window, L"STATIC", L"執行紀錄", 0, 0, font_heading);
        log_edit = control(window, L"EDIT", L"歡迎使用 AutoMouse。請選擇連點、錄製或重播。\r\n儲存與讀取使用程式資料夾內的 macro.rec。\r\n", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP, 0, font_body);
        SendMessageW(log_edit, EM_SETLIMITTEXT, 65535, 0);
        shortcut_text = control(window, L"STATIC", L"F6 開始／停止 · F7 重選位置 · F8 停止 · F9 標記拖曳／穿透", 0, 0, font_small);
        set_busy(0);
        SetTimer(window, 1, 200, NULL);
        return 0;
    case WM_SIZE:
        layout(window);
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *limits = (MINMAXINFO *)lp;
        limits->ptMinTrackSize.x = px(900);
        limits->ptMinTrackSize.y = px(820);
        return 0;
    }
    case WM_PAINT:
        paint_window(window);
        return 0;
    case WM_DRAWITEM:
        draw_button((const DRAWITEMSTRUCT *)lp);
        return TRUE;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        HDC dc = (HDC)wp;
        HWND from = (HWND)lp;
        COLORREF color = COLOR_INK;

        if (from == shortcut_text) color = hotkey_warning ? COLOR_WARN : COLOR_MUTED;
        else if (from == status_text && busy)
            color = InterlockedCompareExchange(&stop_requested, 0, 0) ? COLOR_WARN : COLOR_BLUE;
        else if (from == elapsed_text) color = busy ? COLOR_INK : COLOR_MUTED;
        else if (from == labels[3] || from == labels[4] || from == target_text) color = COLOR_MUTED;
        SetTextColor(dc, color);
        SetBkMode(dc, TRANSPARENT);
        if (from == shortcut_text) return (LRESULT)brush_bg;
        SetBkColor(dc, RGB(255, 255, 255));
        return (LRESULT)brush_white;
    }
    case WM_LBUTTONDOWN: {
        /* 點到輸入框外框內的留白處，也讓對應輸入框取得焦點。 */
        POINT point = { (short)LOWORD(lp), (short)HIWORD(lp) };
        HWND edits[3] = { interval_edit, count_edit, gap_edit };
        RECT box;
        int i;

        for (i = 0; i < 3; i++) {
            field_rect(i, &box);
            if (PtInRect(&box, point) && IsWindowEnabled(edits[i])) {
                int length = GetWindowTextLengthW(edits[i]);
                SetFocus(edits[i]);
                SendMessageW(edits[i], EM_SETSEL, (WPARAM)length, (LPARAM)length);
                break;
            }
        }
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == ID_MODE && HIWORD(wp) == CBN_SELCHANGE) {
            if (!busy) change_position_mode();
            return 0;
        }
        if ((HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS) &&
            (LOWORD(wp) == ID_INTERVAL || LOWORD(wp) == ID_COUNT || LOWORD(wp) == ID_GAP)) {
            RECT box;
            field_rect(LOWORD(wp) == ID_INTERVAL ? 0 : LOWORD(wp) == ID_COUNT ? 1 : 2, &box);
            InvalidateRect(window, &box, FALSE);
            return 0;
        }
        if (HIWORD(wp) != BN_CLICKED) break;
        switch (LOWORD(wp)) {
        case ID_DOUBLE:
            EnableWindow(gap_edit, !busy &&
                SendMessageW(GetDlgItem(window, ID_DOUBLE), BM_GETCHECK, 0, 0) == BST_CHECKED);
            InvalidateRect(window, NULL, FALSE);
            break;
        case ID_CLICK: start_work(JOB_CLICK); break;
        case ID_RECORD: start_work(JOB_RECORD); break;
        case ID_PLAY: start_work(JOB_PLAY); break;
        case ID_SAVE: start_work(JOB_SAVE); break;
        case ID_LOAD: start_work(JOB_LOAD); break;
        case ID_STOP: request_stop(); break;
        case ID_CAPTURE:
            if (!busy && position_mode() != POSITION_CURSOR) start_work(JOB_CAPTURE);
            break;
        case ID_MARKER: toggle_marker_mode(); break;
        case ID_CLEAR: SetWindowTextW(log_edit, L""); break;
        }
        return 0;
    case WM_HOTKEY:
        if (wp == VK_F8) request_stop();
        else if (wp == VK_F7) {
            if (!busy && position_mode() != POSITION_CURSOR) start_work(JOB_CAPTURE);
            else if (busy) printf("請先停止操作，再重選位置。\n");
        }
        else if (wp == VK_F9) toggle_marker_mode();
        else if (wp == VK_F6) {
            if (busy) request_stop();
            else start_work(JOB_CLICK);
        }
        return 0;
    case WM_TIMER:
        refresh_target_text();
        if (busy) {
            wchar_t text[40];
            ULONGLONG seconds = (GetTickCount64() - started_at) / 1000;
            swprintf(text, 40, L"%02llu:%02llu", seconds / 60, seconds % 60);
            SetWindowTextW(elapsed_text, text);
        }
        return 0;
    case MSG_LOG:
        append_log((const char *)lp);
        free((void *)lp);
        return 0;
    case MSG_STARTED:
        if (busy) SetWindowTextW(status_text,
            wp == JOB_CLICK ? L"正在連點 · F6／F8 停止" :
            wp == JOB_RECORD ? L"正在錄製 · F6／F8 停止" :
            wp == JOB_PLAY ? L"正在重播 · F6／F8 停止" :
            wp == JOB_SAVE ? L"正在儲存紀錄……" : L"正在讀取紀錄……");
        return 0;
    case MSG_CAPTURED:
        fixed_target.x = (LONG)(INT_PTR)wp;
        fixed_target.y = (LONG)(INT_PTR)lp;
        fixed_valid = 1;
        refresh_target_text();
        return 0;
    case MSG_DONE:
        if (work_thread) {
            WaitForSingleObject(work_thread, INFINITE);
            CloseHandle(work_thread);
            work_thread = NULL;
        }
        set_busy(0);
        change_position_mode();
        SetWindowTextW(status_text, L"作業已結束，請查看紀錄");
        if (close_when_done) DestroyWindow(window);
        return 0;
    case WM_CLOSE:
        if (busy) {
            close_when_done = 1;
            request_stop();
        } else DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        marker_shutdown();
        KillTimer(window, 1);
        if (f6_registered) UnregisterHotKey(window, VK_F6);
        if (f8_registered) UnregisterHotKey(window, VK_F8);
        if (f7_registered) UnregisterHotKey(window, VK_F7);
        if (f9_registered) UnregisterHotKey(window, VK_F9);
        DeleteObject(font_body);
        DeleteObject(font_small);
        DeleteObject(font_title);
        DeleteObject(font_heading);
        DeleteObject(font_clock);
        DeleteObject(brush_white);
        DeleteObject(brush_bg);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR command, int show)
{
    WNDCLASSEXW klass = {0};
    INITCOMMONCONTROLSEX common = { sizeof common, ICC_STANDARD_CLASSES };
    RECT size;
    MSG message;
    HDC screen;
    wchar_t executable[MAX_PATH], *slash;
    HWND existing;
    DWORD path_length;
    (void)previous;
    (void)command;

    /* 重開時喚回已開啟的面板，避免兩個視窗同時回應快捷鍵。 */
    existing = FindWindowW(WINDOW_CLASS, NULL);
    if (existing) {
        ShowWindow(existing, IsIconic(existing) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(existing);
        return 0;
    }

    SetProcessDPIAware();
    screen = GetDC(NULL);
    dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(NULL, screen);
    InitCommonControlsEx(&common);

    /* 固定使用程式所在資料夾，從捷徑啟動也能找到同一份紀錄。 */
    path_length = GetModuleFileNameW(NULL, executable, MAX_PATH);
    slash = path_length && path_length < MAX_PATH ? wcsrchr(executable, L'\\') : NULL;
    if (!slash) return 1;
    *slash = L'\0';
    if (!SetCurrentDirectoryW(executable)) {
        MessageBoxW(NULL, L"無法使用程式資料夾，請將程式放在可存取的位置。", L"AutoMouse", MB_OK | MB_ICONERROR);
        return 1;
    }

    klass.cbSize = sizeof klass;
    klass.lpfnWndProc = window_proc;
    klass.hInstance = instance;
    klass.hCursor = LoadCursorW(NULL, IDC_ARROW);
    klass.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    klass.lpszClassName = WINDOW_CLASS;
    if (!RegisterClassExW(&klass)) return 1;
    size = (RECT){0, 0, px(960), px(800)};
    AdjustWindowRectEx(&size, WS_OVERLAPPEDWINDOW, FALSE, 0);
    main_window = CreateWindowExW(0, WINDOW_CLASS, L"AutoMouse · 滑鼠自動化工作台",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        (GetSystemMetrics(SM_CXSCREEN) - (size.right - size.left)) / 2,
        (GetSystemMetrics(SM_CYSCREEN) - (size.bottom - size.top)) / 2,
        size.right - size.left, size.bottom - size.top,
        NULL, NULL, instance, NULL);
    if (!main_window) return 1;
    if (!connect_log()) {
        MessageBoxW(main_window, L"無法建立執行紀錄，請關閉後重新開啟。", L"AutoMouse", MB_OK | MB_ICONERROR);
        DestroyWindow(main_window);
        return 1;
    }

    f6_registered = RegisterHotKey(main_window, VK_F6, MOD_NOREPEAT, VK_F6);
    f8_registered = RegisterHotKey(main_window, VK_F8, MOD_NOREPEAT, VK_F8);
    f7_registered = RegisterHotKey(main_window, VK_F7, MOD_NOREPEAT, VK_F7);
    f9_registered = RegisterHotKey(main_window, VK_F9, MOD_NOREPEAT, VK_F9);
    if (!f6_registered || !f8_registered || !f7_registered || !f9_registered) {
        hotkey_warning = 1;
        SetWindowTextW(shortcut_text, L"部分快捷鍵被其他程式使用；可使用面板按鈕，請先關閉其他連點器。");
        printf("部分全域快捷鍵註冊失敗，面板停止按鈕仍可使用。\n");
    }
    ShowWindow(main_window, show == SW_HIDE ? SW_SHOWNORMAL : show);
    UpdateWindow(main_window);
    while (GetMessageW(&message, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(main_window, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    fclose(stdout);
    fclose(stderr);
    if (log_thread) {
        WaitForSingleObject(log_thread, INFINITE);
        CloseHandle(log_thread);
    }
    return (int)message.wParam;
}
