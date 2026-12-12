/* Themed message and question dialogs: dark by default, following the app's theme, in place of Windows'
 * MessageBox and TaskDialog (always light). Plain C (compiles as C++ too), GDI only, no extra libraries.
 *
 * Keyboard: Tab and arrows move the focus, Enter or Space presses the focused button, Esc and the close box give
 * the cancel id, Ctrl+C copies the text. Tests: WM_COMMAND with a button id presses it; WM_COPY copies the text.
 * The dialog's window class is "TDialog". */
#pragma once
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct TdButton {
    int id;
    const wchar_t *label;
    const wchar_t *detail; /* non-NULL: a large choice row (title + one-line explanation) above the footer;
                              for TD_LINK the URL it opens */
    int style;             /* TD_NORMAL, TD_PRIMARY or TD_DANGER, optionally | TD_TAG; or TD_LINK or TD_NOTE */
} TdButton;

/* TD_LINK: a link line under the text (accent, underlined, hand cursor, tooltip "Opens <url> in your browser");
 * activating it opens detail with the browser and leaves the dialog open. TD_NOTE: a small muted line under the
 * links. Both appear in the given order. TD_TAG on a choice row: a "Recommended" tag beside its title. */
enum { TD_NORMAL = 0, TD_PRIMARY = 1, TD_DANGER = 2, TD_LINK = 3, TD_NOTE = 4, TD_OPTION = 5, TD_TAG = 0x10, TD_SEL = 0x20,
       TD_PICK = 0x40 };

/* TD_OPTION: one choice of a group in a form (detail = the group's label; options with the same label form a group,
 * shown as a column of selectable rows beside it). label may hold "text\thint": the hint is shown muted on the right.
 * TD_SEL marks the group's preselected option. TD_PICK: selecting the option calls the picker (td_set_picker), which
 * fills in a path; the row then shows it, and a canceled pick leaves the selection as it was. Options never close the
 * dialog; WM_COMMAND with an option's id selects it (tests). After td_show: td_option_chosen. */
typedef int (*TdPicker)(HWND owner, int id, wchar_t *path, int cap);
void td_set_picker(TdPicker fn);
int td_option_chosen(int group);              /* id selected in group 0, 1, ... of the last dialog (0 = none) */

/* dark: 1 dark, 0 light. text_scale: 1.0 = Segoe UI 10.5 pt (14 px) at the Windows scale (the app's Text size). */
void td_set_style(int dark, float text_scale);
int td_has_variable_font(void);               /* 1 when Segoe UI Variable (Windows 11) is installed */

/* Shows a modal dialog over owner (or centered on the screen) and returns the pressed id, or cancel_id.
 * heading and text may be NULL. check_text non-NULL adds a check box; *check holds its state in and out. */
int td_show(HWND owner, const wchar_t *title, const wchar_t *heading, const wchar_t *text, const TdButton *buttons,
            int n, int default_id, int cancel_id, const wchar_t *check_text, int *check);

/* Drop-in for MessageBoxW: MB_OK, MB_OKCANCEL, MB_YESNO, MB_YESNOCANCEL, MB_RETRYCANCEL, MB_ABORTRETRYIGNORE and
 * MB_DEFBUTTON2/3. Returns IDOK, IDCANCEL, IDYES, IDNO, IDRETRY, IDABORT or IDIGNORE like MessageBoxW. */
int td_message_box(HWND owner, const wchar_t *text, const wchar_t *title, UINT type);

/* Drop-in for TaskDialogIndirect (title, main instruction, content, custom buttons or command links, common
 * buttons, default button, verification check box). Icons, callbacks, links and footers are not shown. Defined
 * when commctrl.h is included before tdialog.h. */
#if defined(_INC_COMMCTRL) || defined(_COMMCTRL_H)
HRESULT td_task_dialog(const TASKDIALOGCONFIG *c, int *pressed, int *radio, BOOL *verified);
#endif

/* The buttons td_message_box shows for a MessageBox type (for tests). Returns the count, fills ids (up to 3). */
int td_buttons_for_type(UINT type, int ids[3], int *default_id, int *cancel_id);

#ifdef __cplusplus
}
#endif
