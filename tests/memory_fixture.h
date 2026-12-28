#pragma once
// Verify that memory policy tests only produced the expected empty slot tree.
static void remove_memory_fixture(const char *dir, const char *game, const char *cfg) {
    char path[256];
    const char *folders[]={"saves/direct","saves","mods","downloads","profiles","backups"};
    assert(unlink(cfg)==0);
    for (unsigned i=0; i<sizeof folders/sizeof *folders; ++i) {
        snprintf(path,sizeof path,"%s/%s",game,folders[i]);
        assert(rmdir(path)==0);
    }
    snprintf(path,sizeof path,"%s/contents",dir);
    assert(!rmdir(game) && !rmdir(path) && !rmdir(dir));
}
