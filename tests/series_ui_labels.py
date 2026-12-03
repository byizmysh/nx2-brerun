"""Check the real menu dictionary and the controller labels for both languages."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = r'''
#include <assert.h>
#include "ui_labels.h"
#include "save_history_menu.h"

int main(void) {
    for (size_t i = 1; i < sizeof ui_dictionary / sizeof *ui_dictionary; ++i)
        assert(strcmp(ui_dictionary[i - 1].english, ui_dictionary[i].english) < 0);
    uint64_t codes[] = {0, 0x53552d6e65, 0x7572, 0x6e65};
    for (size_t n = 0; n < sizeof codes / sizeof *codes; n++) {
        ui_set_console_language(codes[n]);
        assert(ui_russian == (n == 2));
        for (size_t i = 0; i < sizeof ui_dictionary / sizeof *ui_dictionary; ++i)
            assert(!strcmp(ui_label(ui_dictionary[i].english),
                ui_russian ? ui_dictionary[i].russian : ui_dictionary[i].english));
        assert(!strcmp(ui_label(""), ""));
        assert(!strcmp(ui_label("1024 MiB"), "1024 MiB"));
        assert(!strcmp(ui_label("Previous game log"),
            ui_russian ? "Предыдущий журнал игры" : "Previous game log"));
        assert(!strcmp(ui_label("No previous game log saved yet."),
            ui_russian ? "Предыдущего журнала игры пока нет." : "No previous game log saved yet."));
        if (ui_russian)
            for (size_t i = 1; i < HISTORY_ACTION_COUNT; i++) {
                assert(strcmp(ui_label(history_action_name[i]), history_action_name[i]));
                assert(strcmp(ui_label(history_action_detail[i]), history_action_detail[i]));
            }
    }
}
'''
with tempfile.TemporaryDirectory() as work:
    c, exe = Path(work)/'ui.c', Path(work)/'ui'
    c.write_text(source)
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-I'+str(root/'src'),
                    str(c), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print('UI language detection, Russian action labels, all save actions and English fallback passed.')
