"""Both installation folders must be protected during FTP and offline updates."""
from pathlib import Path
import sys
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from recovery_guard import RECORDS, protect_installs
from sd_update import GAME_RECOVERY_JOURNALS


class Card:
    record = None
    def mlsd(self, folder):
        if folder == '/switch':
            return (('NX2-BreRun', {}), ('nx2-brerun-test', {}))
        if self.record == 'read-error':
            raise OSError('lost connection')
        return [(name, {}) for name in ['.LAYERED', '.layered.previous', '.brerun-file-return', '.layered-language', '.brerun-romfs-parts']
                if (folder+'/'+name).casefold() == self.record]


def original(card):
    if card.record == 'old':
        raise RuntimeError('old')


api = SimpleNamespace(Stop=RuntimeError, MARKERS={}, check_donor=original)
protect_installs(api)
assert '.layered' in api.MARKERS['nx2-flow']
assert 'nx2-flow/.layered' in GAME_RECOVERY_JOURNALS
card = Card()
api.check_donor(card)
for folder in ('nx2-brerun', 'nx2-brerun-test'):
    for name in RECORDS:
        path = f'switch/{folder}/{name}'
        assert path in GAME_RECOVERY_JOURNALS
        card.record = '/' + path
        try:
            api.check_donor(card)
        except RuntimeError as err:
            assert card.record in str(err).casefold()
        else:
            raise AssertionError(path)
for record, failure in [('read-error', OSError), ('old', RuntimeError)]:
    card.record = record
    try:
        api.check_donor(card)
    except failure:
        continue
    raise AssertionError(card.record)
print('FTP and offline guards cover both installations, old records and unreadable directories.')
