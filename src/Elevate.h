#pragma once
// Windows-only pieces, kept apart because <windows.h> and JUCE do not mix well.
#ifdef _WIN32
#include <string>

// Runs "<exe> --apply <plan>" through User Account Control and waits.
// Returns the helper's exit code, or -1 if the user said no or it could not start (then *error holds the Windows error).
long runWithUac (const std::wstring& exe, const std::wstring& plan, unsigned long* error = nullptr);

// The plan file if this process was started as "--apply <plan>", otherwise empty.
std::wstring planFromCommandLine();
#endif
