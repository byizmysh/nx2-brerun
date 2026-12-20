"""Check that console locale never changes the current English interface."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = r'''
#include <assert.h>
#include <string.h>
#include "ui_labels.h"
#include "save_history_menu.h"

int main(void) {
    const char *labels[] = {"", "1024 MiB", "Previous game log", "No previous game log saved yet.",
                            "Updates & DLC", "IPS patches", "Game language", "Saved data"};
    for (size_t i = 0; i < sizeof labels / sizeof *labels; ++i)
        assert(!strcmp(ui_label(labels[i]), labels[i]));
    for (size_t i = 1; i < HISTORY_ACTION_COUNT; i++) {
        assert(!strcmp(ui_label(history_action_name[i]), history_action_name[i]));
        assert(!strcmp(ui_label(history_action_detail[i]), history_action_detail[i]));
    }
}
'''
with tempfile.TemporaryDirectory() as work:
    c, exe = Path(work)/'ui.c', Path(work)/'ui'
    c.write_text(source)
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-I'+str(root/'src'),
                    str(c), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print('English interface, game actions and save history labels passed.')
