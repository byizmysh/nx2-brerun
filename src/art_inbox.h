// SPDX-License-Identifier: GPL-2.0-only
#pragma once
// The caller owns the temporary source. A successful import (NULL) adds
// a file to the picker, never an active cover or a Focus background.
const char *br_art_inbox_import(const char *self,const char *source,const char *leaf);
