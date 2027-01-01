/*
===========================================================================
Copyright (C) 2025 the OpenMoHAA team

This file is part of OpenMoHAA source code.

OpenMoHAA source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

OpenMoHAA source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with OpenMoHAA source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/

// main.cpp: Windows implementation of the launcher

#include "launch.h"

#include <Windows.h>
#include <string>
#include <iostream>

std::filesystem::path GetProgramLocation()
{
    wchar_t path[FILENAME_MAX] = {0};
    GetModuleFileNameW(nullptr, path, FILENAME_MAX);

    return std::filesystem::path(path).parent_path();
}

void LaunchProgram(const std::filesystem::path& path, const std::vector<std::string>& argumentList)
{
    PROCESS_INFORMATION processInfo;
    STARTUPINFOW        startupInfo;
    BOOL                returnValue;
    std::wstring        osCommandLine;
    std::wstring        commandLine;
    size_t              argCount = argumentList.size();

    memset(&processInfo, 0, sizeof(processInfo));
    memset(&startupInfo, 0, sizeof(startupInfo));
    startupInfo.cb = sizeof(startupInfo);

    for (size_t i = 0; i < argCount; i++) {
        commandLine += L"\"";
        commandLine += std::wstring(argumentList[i].begin(), argumentList[i].end());
        commandLine += L"\"";
        if (i != argCount - 1) {
            commandLine += L" ";
        }
    }

    osCommandLine = L"\"" + path.wstring() + L"\"";
    osCommandLine += L" ";
    osCommandLine += commandLine;

    returnValue = CreateProcessW(
        path.wstring().c_str(),
        (LPWSTR)osCommandLine.c_str(),
        NULL,
        NULL,
        FALSE,
        0,
        NULL,
        std::filesystem::current_path().wstring().c_str(),
        &startupInfo,
        &processInfo
    );

    if (!returnValue) {
        std::cout << "Error in CreateProcess: " << GetLastError() << std::endl;
        return;
    }

    WaitForSingleObject(processInfo.hProcess, INFINITE);

    CloseHandle(processInfo.hProcess);
    CloseHandle(processInfo.hThread);
}

/*
The mod's options window: a box for each of them, kept in brutal_launcher.cfg beside the launcher from one
start to the next. Play (or Enter) starts the game with them; closing it starts nothing.
*/
#include <fstream>
#include <sstream>

#define ID_PLAY     1001
#define ID_DEFAULTS 1002
#define ID_FIRST    1100

static std::vector<int>  optValues;
static std::vector<HWND> optBoxes;
static bool              optPlay;

static std::filesystem::path OptFile(const std::filesystem::path& location)
{
    return location / "brutal_launcher.cfg";
}

static void OptLoad(const std::filesystem::path& location)
{
    std::ifstream f(OptFile(location));
    std::string   line;

    optValues.clear();
    for (int i = 0; i < brutalNumOptions; i++) {
        optValues.push_back(brutalOptions[i].def);
    }
    while (std::getline(f, line)) {
        size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        std::string name = line.substr(0, eq), value = line.substr(eq + 1);
        for (int i = 0; i < brutalNumOptions; i++) {
            if (name == brutalOptions[i].cvar) {
                optValues[i] = atoi(value.c_str()) ? 1 : 0;
            }
        }
    }
}

static void OptSave(const std::filesystem::path& location)
{
    std::ofstream f(OptFile(location));

    f << "# MoH Brutal Assault launcher options (1 on, 0 off)\n";
    for (int i = 0; i < brutalNumOptions; i++) {
        f << brutalOptions[i].cvar << "=" << optValues[i] << "\n";
    }
}

static LRESULT CALLBACK OptProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND:
        if (LOWORD(wp) == ID_PLAY || LOWORD(wp) == IDOK) {
            for (int i = 0; i < brutalNumOptions; i++) {
                optValues[i] = SendMessageW(optBoxes[i], BM_GETCHECK, 0, 0) == BST_CHECKED ? 1 : 0;
            }
            optPlay = true;
            DestroyWindow(w);
            return 0;
        }
        if (LOWORD(wp) == ID_DEFAULTS) {
            for (int i = 0; i < brutalNumOptions; i++) {
                SendMessageW(optBoxes[i], BM_SETCHECK, brutalOptions[i].def ? BST_CHECKED : BST_UNCHECKED, 0);
            }
            return 0;
        }
        if (LOWORD(wp) == IDCANCEL) {
            DestroyWindow(w);
            return 0;
        }
        break;
    case WM_CLOSE:
        DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

bool ChooseOptions(const std::filesystem::path& location, std::vector<int>& values)
{
    HINSTANCE  inst = GetModuleHandleW(NULL);
    WNDCLASSW  wc;
    HWND       w;
    MSG        m;
    HFONT      font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    const int  rowH = 24, width = 800, colW = 390, rows = (brutalNumOptions + 1) / 2;
    int        y, height;
    RECT       r;

    OptLoad(location);
    values = optValues;
    // (started with -nooptions, or from a script: as last time, no window)
    if (strstr(GetCommandLineA(), "-nooptions")) {
        return true;
    }
    FreeConsole();

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc   = OptProc;
    wc.hInstance     = inst;
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"BrutalLauncherOptions";
    wc.hIcon         = LoadIcon(inst, MAKEINTRESOURCE(1));
    RegisterClassW(&wc);

    height = 50 + rowH * rows + 60; // (two columns: short enough for a small screen)
    r      = {0, 0, width, height};
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);
    w = CreateWindowExW(0, wc.lpszClassName, L"MoH Brutal Assault - options", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                        CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
    if (!w) {
        return true;
    }
    HWND t = CreateWindowExW(0, L"STATIC", L"Choose what to play with. Your choices are kept for next time.",
                             WS_CHILD | WS_VISIBLE, 14, 12, width - 28, 20, w, NULL, inst, NULL);
    SendMessageW(t, WM_SETFONT, (WPARAM)font, TRUE);
    optBoxes.clear();
    for (int i = 0; i < brutalNumOptions; i++) {
        y = 40 + (i % rows) * rowH;
        std::wstring label(brutalOptions[i].label, brutalOptions[i].label + strlen(brutalOptions[i].label));
        HWND b = CreateWindowExW(0, L"BUTTON", label.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 18 + (i / rows) * colW, y,
                                 colW - 24, rowH - 2, w, (HMENU)(INT_PTR)(ID_FIRST + i), inst, NULL);
        SendMessageW(b, WM_SETFONT, (WPARAM)font, TRUE);
        SendMessageW(b, BM_SETCHECK, optValues[i] ? BST_CHECKED : BST_UNCHECKED, 0);
        optBoxes.push_back(b);
    }
    y = 40 + rows * rowH + 12;
    HWND d = CreateWindowExW(0, L"BUTTON", L"Defaults", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 18, y, 100, 30, w,
                             (HMENU)ID_DEFAULTS, inst, NULL);
    HWND p = CreateWindowExW(0, L"BUTTON", L"Play", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, width - 138, y,
                             120, 30, w, (HMENU)ID_PLAY, inst, NULL);
    SendMessageW(d, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessageW(p, WM_SETFONT, (WPARAM)font, TRUE);
    ShowWindow(w, SW_SHOW);
    SetForegroundWindow(w);
    SetFocus(p);
    optPlay = false;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(w, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    if (!optPlay) {
        return false;
    }
    OptSave(location);
    values = optValues;
    return true;
}
