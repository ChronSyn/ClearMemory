#pragma once
#include "app.h"

enum TrayState { TRAY_IDLE, TRAY_CLEARING, TRAY_PAUSED, TRAY_WARNING };

// level: memory in use, 0..1. Caller owns the returned icon (DestroyIcon).
HICON MakeTrayIcon(int size, TrayState state, bool lightTaskbar, double level);
