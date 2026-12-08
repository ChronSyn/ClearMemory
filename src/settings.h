// Settings stored in an INI file, either in %APPDATA%\Clear Memory or next to the exe.
#pragma once
#include "app.h"

void SettingsDefaults(Settings* s);
void SettingsLoad(Settings* s);                 // picks the active location automatically
bool SettingsLoadFrom(Settings* s, const wchar_t* path);   // defaults + that file; false if missing
bool SettingsActiveFileExists();               // after SettingsLoad: is there a file at SettingsPath()?
void SettingsSave(const Settings* s);
const wchar_t* SettingsPath();                  // active file
void SettingsAppDataPath(wchar_t* out, int cap);
void SettingsPortablePath(wchar_t* out, int cap);
// Moves the file to the other location. Returns false (and leaves things unchanged) on failure.
bool SettingsSetPortable(Settings* s, bool portable, wchar_t* err, int errCap);
bool SettingsExport(const Settings* s, const wchar_t* path);
bool SettingsImport(Settings* s, const wchar_t* path); // validates and replaces current settings
void SettingsClampAll(Settings* s);
// The steps that will actually run: ops, minus working sets and the modified list in SSD-friendly mode.
void SettingsEffectiveOps(const Settings* s, bool ops[STEP_COUNT]);
bool StepBlockedBySsdMode(int step);   // working sets and the modified list
