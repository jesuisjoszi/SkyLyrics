"""Simulate a slow first lookup and a track switch without a player or network."""
import sys
import time
from pathlib import Path
from threading import Event
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'src'))
import helper

records = []
release = Event()
pause = time.sleep


def lookup(title, *_):
    if title == 'old':
        release.wait(2)
    else:
        release.set()
    return '[00:01.00]' + title


def state(name):
    return dict(name=name, title='new' if len(records) >= 5 else 'old',
                artist='artist', album='', status='Playing', pos=0, len=90000)


def output(record):
    records.append(record)
    if len(records) > 24:
        raise BrokenPipeError()


helper.get_lyrics = lookup
helper.players = lambda: ['music']
helper.player_state = state
helper.emit = output
with patch.object(helper.subprocess, 'run'), patch.object(helper.time, 'sleep', lambda _: pause(.01)):
    assert helper.main() == 0
assert release.is_set()
assert len([r for r in records if r.startswith('P\t')]) >= 5
assert [r for r in records if r.startswith('L\t')] == ['L\t1000\tnew\t'], records
assert not any(r.startswith('X\t') for r in records)
print('track switch ok')
