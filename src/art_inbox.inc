// SPDX-License-Identifier: GPL-2.0-only
// Called on the transfer worker. Validate both the image and its name before
// touching cards/. A duplicate file cannot overwrite an artist's original.
const char *br_art_inbox_import(const char *self,const char *source,const char *leaf) {
    if (!source || !leaf || !safe_name(leaf) || !image_name(leaf) || strpbrk(leaf,"*?\"<>|"))
        return "Choose a JPEG or PNG with a valid file name.";
    char root[512], base[1024], target[1300], temp[1100];
    struct stat st;
    if (!iz_app_data_prepare(self) || !iz_app_data_path(self,"cards",root,sizeof root) ||
        (mkdir(root,0777) && errno!=EEXIST) || !art_directory(base,root,""))
        return "Cannot open the cards folder.";
    snprintf(target,sizeof target,"%s/%s",base,leaf);
    if (!lstat(target,&st) || errno!=ENOENT) return "This image already exists. Choose a different file name.";
    Buffer input={.bytes=malloc(COVER_BYTES_LIMIT)};
    size_t bytes;
    Cover check={0};
    if (!input.bytes || !read_image(source,&input,&bytes) || !cover_decode(&check,input.bytes,bytes)) {
        free(input.bytes);
        return "Invalid image. Use a JPEG or PNG up to 1 MiB and 2048 pixels per side.";
    }
    cover_clear(&check);
    snprintf(temp,sizeof temp,"%s/.mtp-image.tmp",base);
    bool ok=(!lstat(temp,&st) ? S_ISREG(st.st_mode) : errno==ENOENT);
    FILE *out=ok ? fopen(temp,"wb") : NULL;
    ok=out && fwrite(input.bytes,1,bytes,out)==bytes && !fflush(out) && !fsync(fileno(out));
    if (out && fclose(out)) ok=false;
    free(input.bytes);
    ok=ok && lstat(target,&st) && errno==ENOENT && !rename(temp,target);
    if (out && !ok) unlink(temp);
    return ok ? NULL : "Could not save the image. Check free space on microSD.";
}

// Store the override separately. Original banners and cover images are left
// untouched. The reader accepts the backup if power is lost between renames.
static bool apply_background(BrArtRequest *r,Buffer *scratch) {
    BrArtPicker *p=r->picker;
    char dir[544],path[592],temp[624],backup[624];
    struct stat st;
    if (!p->wide || !r->id) return false;
    snprintf(dir,sizeof dir,"%s/banners",r->dir);
    if ((mkdir(dir,0777) && errno!=EEXIST) || lstat(dir,&st) || !S_ISDIR(st.st_mode)) return false;
    snprintf(path,sizeof path,"%s/%016llX.focus",dir,(unsigned long long)r->id);
    snprintf(temp,sizeof temp,"%s.tmp",path);
    snprintf(backup,sizeof backup,"%s.previous",path);
    bool active=!lstat(path,&st);
    if (active ? !S_ISREG(st.st_mode) : errno!=ENOENT) return false;
    if (!lstat(temp,&st) ? !S_ISREG(st.st_mode) : errno!=ENOENT) return false;
    if (!lstat(backup,&st) ? !S_ISREG(st.st_mode) : errno!=ENOENT) return false;
    FILE *f=fopen(temp,"wb");
    if (!f) return false;
    bool ok=fwrite(p->data,1,p->size,f)==p->size && !fflush(f) && !fsync(fileno(f));
    if (fclose(f)) ok=false;
    size_t bytes;
    ok=ok && read_image(temp,scratch,&bytes) && bytes==p->size &&
       !memcmp(scratch->bytes,p->data,bytes) && !atomic_load(&r->cancel);
    return iz_finish_config(path,backup,temp,active,ok);
}
