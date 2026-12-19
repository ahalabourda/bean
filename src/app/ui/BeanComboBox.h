#pragma once
#include <windows.h>
#include <commctrl.h>
void DrawStyledComboItem(const DRAWITEMSTRUCT *drawInfo);
void AttachBeanComboBox(HWND combo, int popupRows = 8);
void DismissCustomComboPopup();
void ScheduleModernComboRedraw(HWND combo);
