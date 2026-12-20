"""Extend the shared FTP installer with BreRun's per-installation recovery records."""

RECORDS = {'.layered', '.layered.previous', '.brerun-file-return', '.layered-language', '.brerun-romfs-parts'}
EXTERNAL_OWNER = 'nx2-flow'


def protect_installs(api):
    api.MARKERS.setdefault('nx2-brerun-test', set()).add('.layered-language')
    api.MARKERS.setdefault(EXTERNAL_OWNER, set()).add('.layered')
    original = api.check_donor

    def check(ftp):
        original(ftp)
        # A failed directory listing must stop installation just like a live journal.
        installs = {name.casefold(): name for name, _ in ftp.mlsd('/switch')}
        for folder in ('nx2-brerun', 'nx2-brerun-test'):
            if folder not in installs:
                continue
            directory = '/switch/' + installs[folder]
            for name, _ in ftp.mlsd(directory):
                if name.casefold() in RECORDS:
                    raise api.Stop('Donor recovery pending: ' + directory + '/' + name)

    api.check_donor = check
