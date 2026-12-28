// SPDX-License-Identifier: GPL-2.0-only
// Keep individual choices even for games that are absent during a scan.
// No write is needed for inherited entries, including new library additions.
#define PIN_FILE IZ_SHORTCUT_ROOT "/shortcuts/pins.v1"
_Static_assert(sizeof(IzPinRule) == 34, "Fixed size private pin rule");

static size_t pin_pos(const IzPinRules *set, const char *id) {
    size_t lo=0, hi=set->count;
    while (lo<hi) {
        const size_t mid=lo+(hi-lo)/2;
        if (strcmp(set->rules[mid].id,id)<0) lo=mid+1;
        else hi=mid;
    }
    return lo;
}

int iz_pin_get(const IzPinRules *set, const char *id) {
    const size_t at=pin_pos(set,id);
    return at<set->count && !strcmp(set->rules[at].id,id) ? set->rules[at].mode : IZ_PIN_DEFAULT;
}

bool iz_pin_set(IzPinRules *set, const char *id, int mode) {
    if (!iz_shortcut_id(id) || mode<IZ_PIN_DEFAULT || mode>IZ_PIN_NEVER) return false;
    const size_t at=pin_pos(set,id);
    IzPinRule *row=set->rules+at;
    const bool existing=at<set->count && !strcmp(row->id,id);
    if (mode==IZ_PIN_DEFAULT) {
        if (existing) {
            --set->count;
            memmove(row,row+1,(set->count-at)*sizeof *row);
        }
        return true;
    }
    if (!existing) {
        if (set->count>=IZ_PIN_RULE_LIMIT) return false;
        memmove(row+1,row,(set->count-at)*sizeof *row);
        ++set->count;
        strcpy(row->id,id);
    }
    row->mode=(unsigned char)mode;
    return true;
}

static uint64_t pin_sum(const IzPinRules *set) {
    const unsigned char *bytes=(const unsigned char *)set->rules;
    uint64_t hash=UINT64_C(14695981039346656037);
    for (size_t i=0;i<set->count*sizeof *set->rules;++i) hash=(hash^bytes[i])*UINT64_C(1099511628211);
    return hash;
}

static bool valid_pins(const IzPinRules *set) {
    if (set->count>IZ_PIN_RULE_LIMIT) return false;
    for (size_t i=0;i<set->count;++i) {
        const IzPinRule *p=set->rules+i;
        if (!iz_shortcut_id(p->id) || (p->mode!=IZ_PIN_ALWAYS && p->mode!=IZ_PIN_NEVER) ||
            (i && strcmp(p[-1].id,p->id)>=0)) return false;
    }
    return true;
}

int iz_pins_read(IzPinRules *out, const IzShortcuts *catalog) {
    out->count=0;
    bool dir=directory(IZ_SHORTCUT_ROOT,false) && directory(IZ_SHORTCUT_ROOT "/shortcuts",false);
    if (!dir && errno!=ENOENT) return IZ_SHORTCUT_INVALID;
    FILE *f=dir ? open_regular(PIN_FILE) : NULL;
    if (dir && !f && errno==ENOENT) f=open_regular(PIN_FILE ".previous");
    if (!f) {
        if (errno!=ENOENT) return IZ_SHORTCUT_INVALID;
        // All pre-1.2-2 shortcuts were created manually.
        for (size_t i=0;i<catalog->count;++i)
            if (!iz_pin_set(out,catalog->entries[i].id,IZ_PIN_ALWAYS)) return IZ_SHORTCUT_INVALID;
        return IZ_SHORTCUT_MISSING;
    }
    unsigned char h[20];
    bool ok=fread(h,1,sizeof h,f)==sizeof h && !memcmp(h,"BRPINS1\n",8) && number(h+8,4)<=IZ_PIN_RULE_LIMIT;
    if (ok) {
        out->count=(size_t)number(h+8,4);
        ok=fread(out->rules,sizeof *out->rules,out->count,f)==out->count && fgetc(f)==EOF && !ferror(f) &&
           valid_pins(out) && pin_sum(out)==number(h+12,8);
    }
    if (fclose(f) || !ok) { out->count=0; return IZ_SHORTCUT_INVALID; }
    return IZ_SHORTCUT_READY;
}

bool iz_pins_write(const IzPinRules *set) {
    if (!valid_pins(set) || !export_dir(true)) return false;
    struct stat st;
    bool active=!lstat(PIN_FILE,&st);
    if (active ? !S_ISREG(st.st_mode) : errno!=ENOENT) return false;
    if (unlink(PIN_FILE ".tmp") && errno!=ENOENT) return false;
    FILE *f=fopen(PIN_FILE ".tmp","wbx");
    if (!f) return false;
    unsigned char h[20]="BRPINS1\n";
    put(h+8,set->count,4);
    put(h+12,pin_sum(set),8);
    bool ok=flush_close(f,fwrite(h,1,sizeof h,f)==sizeof h &&
        fwrite(set->rules,sizeof *set->rules,set->count,f)==set->count);
    bool moved=false;
    if (ok && active) {
        moved=(!unlink(PIN_FILE ".previous") || errno==ENOENT) && !rename(PIN_FILE,PIN_FILE ".previous");
        ok=moved;
    }
    if (ok) ok=!rename(PIN_FILE ".tmp",PIN_FILE);
    if (!ok) {
        if (moved) rename(PIN_FILE ".previous",PIN_FILE);
        unlink(PIN_FILE ".tmp");
    }
    return ok;
}
#undef PIN_FILE
