/* marker.c - 小型標記視窗（L2 功能）
 *
 * 用獨立執行緒開一個永遠在最上層、半透明的小方塊：
 *  - 拖曳模式（預設）：可以按住拖曳移動，點擊被視窗吃掉
 *  - 穿透模式：加上 WS_EX_TRANSPARENT，滑鼠點擊直接穿透到後面的視窗
 * 兩種模式用 F9 切換。主程式用 marker_pos() 讀取視窗中心座標，
 * 固定點連點模式就把滑鼠移去那裡再點。
 *
 * 注意：本檔需要加入編譯命令，例如：
 *   gcc -Wall -Wextra main.c clicker.c recorder.c hotkey.c marker.c -luser32
 */
#include <windows.h>
#include <stdio.h>
#include "marker.h"

#define MARKER_SIZE_W 24   /* 小方塊寬高（像素） */
#define MARKER_SIZE_H 24
#define MARKER_CLASS "MarkerHelperWindow"

#define WM_MARKER_UPDATE (WM_APP + 1)  /* 通知視窗執行緒重新套用穿透樣式 */
#define WM_MARKER_MOVE (WM_APP + 2)    /* 通知視窗執行緒把標記移到指定中心座標 */
#define WM_MARKER_SHOW (WM_APP + 3)

/* 共享狀態：主執行緒讀、視窗執行緒寫，都是 volatile 的整數，
 * 32 位元的讀寫在 Windows 上是原子的，不會讀到寫一半的值。 */
static volatile LONG g_x, g_y;        /* 目前中心座標 */
static volatile LONG g_mode;          /* MARKER_MODE_DRAG / MARKER_MODE_THROUGH */
static volatile LONG g_ready;         /* 1＝視窗建立完成 */
static HANDLE g_hwnd_ready;           /* 事件：標記視窗已建立 */
static HANDLE g_thread;
static HWND g_hwnd;                   /* 標記視窗（建立後唯讀） */

/* 依目前模式套用／移除「點擊穿透」 */
static int apply_through(HWND hwnd)
{
    LONG_PTR ex = GetWindowLongPtr(hwnd, GWL_EXSTYLE);

    if (g_mode == MARKER_MODE_THROUGH)
        ex |= WS_EX_TRANSPARENT;
    else
        ex &= ~WS_EX_TRANSPARENT;
    SetLastError(0);
    if (!SetWindowLongPtr(hwnd, GWL_EXSTYLE, ex) && GetLastError() != 0) return 0;
    /* 補上 SWP 旗標，樣式變更才會立刻生效 */
    return SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED) &&
        ((GetWindowLongPtr(hwnd, GWL_EXSTYLE) & WS_EX_TRANSPARENT) != 0) ==
        (g_mode == MARKER_MODE_THROUGH);
}

/* 讓視窗以 (x, y) 為中心 */
static int move_to_center(HWND hwnd, int x, int y)
{
    if (!SetWindowPos(hwnd, NULL,
                 x - MARKER_SIZE_W / 2, y - MARKER_SIZE_H / 2, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE)) return 0;
    g_x = x;
    g_y = y;
    return 1;
}

static LRESULT CALLBACK marker_wndproc(HWND hwnd, UINT msg,
                                       WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_PAINT: {
        /* 半透明底色加一圈明顯的邊框，方便辨認位置 */
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, (HBRUSH)(COLOR_HIGHLIGHT + 1));
        DrawEdge(hdc, &rc, BDR_SUNKENOUTER, BF_RECT);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
        /* 只有拖曳模式才接收滑鼠事件；按下左鍵開始拖曳並捕捉滑鼠 */
        if (g_mode == MARKER_MODE_DRAG)
            SetCapture(hwnd);
        return 0;
    case WM_MOUSEMOVE:
        /* 拖曳中：視窗跟隨滑鼠，並即時更新中心座標 */
        if ((wParam & MK_LBUTTON) && g_mode == MARKER_MODE_DRAG) {
            POINT pt;
            GetCursorPos(&pt);
            move_to_center(hwnd, pt.x, pt.y);
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd)
            ReleaseCapture();
        return 0;
    case WM_MARKER_UPDATE:
        /* 模式剛被主執行緒改過，重新套用穿透／拖曳樣式 */
        if (GetCapture() == hwnd) ReleaseCapture();
        g_mode = wParam ? MARKER_MODE_THROUGH : MARKER_MODE_DRAG;
        return apply_through(hwnd);
    case WM_MARKER_MOVE: {
        /* 主執行緒要求把標記移到 (x, y)：兩個座標打包在 wParam 裡 */
        int x = (int)(INT_PTR)wParam;
        int y = (int)(INT_PTR)lParam;
        return move_to_center(hwnd, x, y);
    }
    case WM_MARKER_SHOW:
        if (GetCapture() == hwnd) ReleaseCapture();
        ShowWindow(hwnd, wParam ? SW_SHOWNOACTIVATE : SW_HIDE);
        return IsWindowVisible(hwnd) == (wParam != 0);
    case WM_DESTROY:
        g_ready = 0;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

/* 標記視窗的執行緒：建立視窗、跑訊息迴圈，結束時清掉 */
static DWORD WINAPI marker_thread(LPVOID arg)
{
    WNDCLASSEXA wc;
    HWND hwnd;
    MSG msg;
    POINT pt;
    (void)arg;

    ZeroMemory(&wc, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = marker_wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hCursor = LoadCursorA(NULL, MAKEINTRESOURCEA(32512));
    wc.lpszClassName = MARKER_CLASS;
    if (!RegisterClassExA(&wc)) {
        fprintf(stderr, "marker: RegisterClassEx failed (%lu)\n", GetLastError());
        SetEvent(g_hwnd_ready);
        return 1;
    }

    /* 永遠在最上層＋不工作列按鈕＋半透明；初始位置＝目前滑鼠位置 */
    GetCursorPos(&pt);
    hwnd = CreateWindowExA(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW,
        MARKER_CLASS, "Marker", WS_POPUP | WS_VISIBLE,
        pt.x - MARKER_SIZE_W / 2, pt.y - MARKER_SIZE_H / 2,
        MARKER_SIZE_W, MARKER_SIZE_H,
        NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) {
        fprintf(stderr, "marker: CreateWindowEx failed (%lu)\n", GetLastError());
        UnregisterClassA(MARKER_CLASS, wc.hInstance);
        SetEvent(g_hwnd_ready);
        return 1;
    }
    SetLayeredWindowAttributes(hwnd, 0, 160, LWA_ALPHA); /* 約 63% 不透明 */
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    g_mode = MARKER_MODE_DRAG;
    g_x = pt.x;
    g_y = pt.y;
    g_hwnd = hwnd;
    g_ready = 1;
    SetEvent(g_hwnd_ready);

    /* 訊息迴圈；視窗關閉（PostQuitMessage）後結束 */
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    UnregisterClassA(MARKER_CLASS, wc.hInstance);
    g_ready = 0;
    g_hwnd = NULL;
    return 0;
}

void marker_init(void)
{
    if (g_hwnd_ready) {
        if (g_thread && WaitForSingleObject(g_thread, 0) == WAIT_OBJECT_0) {
            CloseHandle(g_thread);
            CloseHandle(g_hwnd_ready);
            g_thread = NULL;
            g_hwnd_ready = NULL;
        } else return;
    }
    g_hwnd_ready = CreateEvent(NULL, TRUE, FALSE, NULL);
    if (!g_hwnd_ready) return;
    g_thread = CreateThread(NULL, 0, marker_thread, NULL, 0, NULL);
    if (!g_thread) {
        CloseHandle(g_hwnd_ready);
        g_hwnd_ready = NULL;
    } else {
        WaitForSingleObject(g_hwnd_ready, 2000);
    }
}

int marker_ready(void)
{
    return g_ready != 0 && g_hwnd_ready != NULL;
}

int marker_mode(void)
{
    return (int)g_mode;
}

void marker_set_through(int on)
{
    marker_set_mode_checked(on);
}

int marker_pos(int *x, int *y)
{
    RECT rect;
    if (!x || !y || !marker_ready() || !GetWindowRect(g_hwnd, &rect)) return 0;
    *x = rect.left + (rect.right - rect.left) / 2;
    *y = rect.top + (rect.bottom - rect.top) / 2;
    return 1;
}

int marker_move_to(int x, int y)
{
    DWORD_PTR result = 0;
    if (!marker_ready()) return 0;
    return SendMessageTimeoutA(g_hwnd, WM_MARKER_MOVE,
        (WPARAM)(INT_PTR)x, (LPARAM)(INT_PTR)y, SMTO_ABORTIFHUNG, 1000, &result)
        && result == 1;
}

int marker_set_mode_checked(int through)
{
    DWORD_PTR result = 0;
    if (!marker_ready()) return 0;
    return SendMessageTimeoutA(g_hwnd, WM_MARKER_UPDATE, through != 0, 0,
        SMTO_ABORTIFHUNG, 1000, &result) && result == 1;
}

int marker_show(int visible)
{
    DWORD_PTR result = 0;
    if (!marker_ready()) return 0;
    return SendMessageTimeoutA(g_hwnd, WM_MARKER_SHOW, visible != 0, 0,
        SMTO_ABORTIFHUNG, 1000, &result) && result == 1;
}

void marker_shutdown(void)
{
    if (g_hwnd_ready) WaitForSingleObject(g_hwnd_ready, 2000);
    if (g_hwnd) PostMessageA(g_hwnd, WM_CLOSE, 0, 0);
    if (g_thread) {
        /* 視窗只處理自己的訊息，不等待面板；避免遺留背景視窗。 */
        WaitForSingleObject(g_thread, INFINITE);
        CloseHandle(g_thread);
        g_thread = NULL;
    }
    if (g_hwnd_ready) CloseHandle(g_hwnd_ready);
    g_hwnd_ready = NULL;
}
