// SPDX-License-Identifier: GPL-2.0-only
// Runs inside the existing Switch 1 archive reader, on a dedicated DLC job.
// The normal application import and the ExeFS writer are never entered here.
typedef struct {
    IzDlcRequest *job;
    FILE *stream;
    uint64_t written;
} DlcOutput;

static bool dlc_begin(void *p, uint64_t size) {
    DlcOutput *out=p;
    if (out->stream || size<0x200 || size>INT64_MAX) return false;
    out->job->bytes=size;
    out->stream=fopen(out->job->file,"w+b");
    return out->stream!=NULL;
}

static bool dlc_write(void *p, uint64_t at, const void *buf, size_t length) {
    DlcOutput *out=p;
    if (!out->stream || at!=out->written || at>out->job->bytes || length>out->job->bytes-at ||
        fwrite(buf,1,length,out->stream)!=length) return false;
    out->written+=length;
    return true;
}

static bool dlc_commit(void *p) {
    DlcOutput *out=p;
    if (!out->stream || out->written!=out->job->bytes) return false;
    bool ok=close_synced(out->stream);
    out->stream=ok ? fopen(out->job->file,"rb") : NULL;
    return out->stream!=NULL;
}

static bool dlc_read(void *p, uint64_t at, void *buf, size_t length) {
    DlcOutput *out=p;
    return out->stream && at<=out->written && length<=out->written-at &&
        !fseeko(out->stream,(off_t)at,SEEK_SET) && fread(buf,1,length,out->stream)==length;
}

static bool dlc_progress(void *p, uint64_t done, uint64_t total) {
    IzDlcRequest *job=((DlcOutput *)p)->job;
    return !job->progress || job->progress(job->context,done,total);
}

static bool import_addon(IzNszImport *job, Pkg *pkg) {
    IzDlcRequest *dlc=job->preview->dlc;
    const PkgMeta *meta=pkg_meta(pkg,META_AOC,0);
    if (!meta || meta->other_id!=dlc->game || meta->title_id!=dlc->id ||
        pkg_meta(pkg,META_AOC,1) || pkg_meta(pkg,META_APPLICATION,0) || pkg_meta(pkg,META_PATCH,0))
        return error(job,"Expected one add-on for this game. Check the package or disable it.");
    if (meta->required && (!dlc->version_known || meta->required>dlc->version))
        return error(job,"This DLC needs a newer game update. Enable the update or turn this DLC off.");
    const PkgContent *data=pkg_meta_content(meta,CONTENT_DATA,0);
    int index=data ? pkg_content_entry(pkg,data) : -1;
    if (index<0 || index>=pkg->count || pkg->entries[index].program_id!=dlc->id ||
        (pkg->entries[index].content_type!=NCA_DATA && pkg->entries[index].content_type!=NCA_PUBLIC_DATA))
        return error(job,"The DLC data is missing or belongs to another title.");
    dlc->required=meta->required;
    dlc->revision=meta->version;
    Nca content={0};
    DlcOutput out={.job=dlc};
    const RomfsSink sink={&out,dlc_begin,dlc_write,dlc_commit,dlc_read,dlc_progress};
    bool ok=nca_open(pkg,index,&content,job->error,sizeof job->error) &&
            stage_romfs(&content,NULL,&sink,job->error,sizeof job->error);
    if (out.stream && fclose(out.stream)) ok=false;
    nca_close(&content);
    return ok;
}
