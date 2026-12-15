/* hotkey.c - 快捷鍵偵測（組長） */
#include <windows.h>
#include "app.h"

/* 只在「放開變成按下」的瞬間回傳 1，這樣按住不放只算一次 */
int key_pressed(int vk)
{
    static int was_down[256];
    int down, pressed;

    if (vk < 0 || vk > 255) return 0;
    down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    pressed = down && !was_down[vk];
    was_down[vk] = down;
    return pressed;
}

int wait_ms(int ms)
{
    DWORD start = GetTickCount();
    do {
        if (key_pressed(VK_F6) || key_pressed(VK_F8)) return 1;
        Sleep(1);
    } while (GetTickCount() - start < (DWORD)ms);
    return 0;
}
