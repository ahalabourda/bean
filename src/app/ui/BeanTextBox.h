#pragma once
#include <windows.h>
struct AppContext;
HWND CreateBeanTextBox(HWND parent, int controlId, const wchar_t *initialText, LONG_PTR style,
                       AppContext *ctx = nullptr);
void SetBeanTextBoxPlaceholder(HWND hwnd, const wchar_t *placeholder);
bool CopyBeanTextBoxText(HWND hwnd);
