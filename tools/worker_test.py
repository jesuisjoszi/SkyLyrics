"""helper.py without a player or network: names, lookups, then a slow first lookup and a track switch."""
import os
import sys
import time
from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Event
from unittest.mock import patch
from urllib.parse import unquote

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'src'))
import helper


def same(got, want, what):
    assert got == want, f'{what}: got {got!r}, want {want!r}'


def searches(artist, title):
    """The first question of every try (what helper.ps1 asks too, see worker_test.ps1)."""
    asked = []

    def get_json(url):
        asked.append(unquote(url))
        if down:
            helper.net.no_answer = True
            raise OSError('down')
        return {}
    helper.get_json = get_json
    same(helper.get_lyrics(title, artist, '', 200), None, 'nothing found')
    return [u.split('q=')[1] for u in asked if 'search?q=' in u]


# Names as players send them.
same(helper.core_title('Mercedesy - Official Video'), 'Mercedesy', 'official video')
same(helper.core_title('Toc Toc (Tik Tok viral song) #tiktok #trending'), 'Toc Toc', 'hashtags')
same(helper.core_title('All eyes on me | Remix |4k'), 'All eyes on me', 'after |')
same(helper.core_title('Song #1'), 'Song #1', 'a number is no hashtag')
same(helper.core_title('Video Killed The Radio Star'), 'Video Killed The Radio Star', 'video in a title')
same(helper.core_title('Heroes - 2017 Remaster'), 'Heroes', 'remaster')
same(helper.main_artist('Kayah i Bregovic'), 'Kayah', 'joined with i')
same(helper.main_artist('Florence and the Machine', whole=True), 'Florence and the Machine', 'one band')
same(helper.main_artist('Queen - Topic'), 'Queen', 'topic')
same(helper.same_artist('The Others', 'The Smiths Home'), False, 'only "the" in common')
same(helper.same_artist('The Smiths', 'Smiths Home'), True, 'the name without "the"')
same(helper.norm('Mi\u0142o\u015b\u0107'), 'milosc', 'accents')
same(helper.norm('\uac00\ub098'), '\uac00\ub098', 'Korean stays whole')
same(helper.same_song('Vision', 203, 'Vision', 200, 'Somebody Else', 'Zed Vision'), False, 'same title, other artist')
same(helper.same_song('Vision', 201, 'Vision', 200, 'Somebody Else', 'uploader Vision'), True, 're-upload')
same(helper.same_song('Vision (Live)', 203, 'Vision', 200, 'Zed & Co', 'Zed Vision'), True, 'same artist')
same(helper.same_song('Vision', 210, 'Vision', 200, 'Zed', 'Zed Vision'), False, 'other length')

# Credits go, the chorus with all its times and a sung line with a colon stay.
lrc = '[00:00.00]composer : X\n[00:01.00]Test - Artist\n[00:15.00][01:05.00]Chorus\n[00:22.00]she said: yes\n[00:30.00]more'
same(len(helper.strip_credits(lrc, 'Test').split('\n')), 3, 'credits')

# What reaches the game.
same(helper.lyric_rows('[offset:500]\n[00:10.00]one\n[00:20.00]two\n[00:10.00]eins\n[00:20.00]zwei', 60000),
     [(9500, 'one', ''), (19500, 'two', '')], 'offset and translation')
same(helper.lyric_rows('[00:01.00]<00:01.00>a <00:01.50>b', 60000), [(1000, 'a b', '0,500')], 'word times')
same(helper.lyric_rows('#plain\n' + 'x\n' * 40, 0)[39][0], 148400, 'plain text, unknown length')
same(helper.lyric_rows('', 0), [], 'nothing')
same(helper.clean('a\u3000b'), 'a b', 'the Japanese space')

with TemporaryDirectory() as tmp:
    helper.cache_dir, helper.my_dir = tmp + '/cache', tmp + '/my-lyrics'
    down = False
    same(searches('Tobi King', 'TOBI KING - Samochody (Oficjalny wideoklip)'), ['TOBI KING Samochody'], 'own channel')
    same(searches('BandVEVO', 'Band - Song (Official Video)'), ['Band Song'], 'vevo channel')
    same(searches('MYSTIC', 'Juicy J - Thug'), ['MYSTIC Juicy J - Thug', 'Juicy J Thug'], 'other channel')
    same(searches('Akcent', 'Mercedesy - Akcent'), ['Akcent Mercedesy'], 'song first')
    same(searches('', 'Kult - Arahja'), ['Kult Arahja'], 'no artist')
    same(searches('', 'Kult \u2014 Baranek'), ['Kult Baranek'], 'a long dash')
    same(searches('NENA', 'NENA | 99 Luftballons [1983]'), ['NENA 99 Luftballons'], 'artist before a bar')
    same(searches('Iron Maiden', 'Iron Maiden | Official Video'), ['Iron Maiden Iron Maiden'], 'no song after the bar')
    same(searches('Queen', 'Innuendo - Remastered 2011'), ['Queen Innuendo'], 'a remaster is no other song')
    same(searches('MYSTIC', 'Oasis - Live Forever - Remastered'), ['MYSTIC Oasis', 'Oasis Live Forever'], 'a song called Live ...')
    same(searches('', 'YouTube Music'), [], 'a page is not a song')
    same(searches('MYSTIC', 'Juicy J - Thug'), [], 'a miss is remembered')
    down = True
    try:
        searches('Zed', 'Gone')
        raise AssertionError('no error')
    except OSError as e:
        assert 'did not answer' in str(e), e
    down = False
    same(searches('Zed', 'Gone'), ['Zed Gone'], 'no answer is not a miss')
    # Another artist's song of the same name is refused, the right one is taken and cached.
    helper.get_json = lambda url: [
        dict(trackName='Vision', artistName='Else', duration=203, syncedLyrics='[00:01.00]wrong'),
        dict(trackName='Vision', artistName='Zed', duration=204, syncedLyrics='[00:01.00]right')] if 'search' in url else {}
    same(helper.get_lyrics('Vision', 'Zed', '', 200), '[00:01.00]right', 'artist check')
    helper.get_json = None
    same(helper.get_lyrics('Vision', 'Zed', '', 200), '[00:01.00]right', 'cache')
    # An own file saved on an older Windows.
    Path(helper.my_dir, 'old.lrc').write_bytes('[00:01.00]Mi\u0142o\u015b\u0107'.encode('cp1250'))
    same(helper.get_lyrics('old', 'x', '', 1), '[00:01.00]Mi\u0142o\u015b\u0107', 'old code page')
    Path(helper.my_dir, 'Iron and Wine - Home.lrc').write_text('[00:01.00]mine')
    same(helper.get_lyrics('Home (Official Video)', 'Iron and Wine', '', 1), '[00:01.00]mine', 'own file of a band with "and"')
    # Show lyrics = Off is read from settings.ini, again only after it changed.
    ini = Path(tmp, 'settings.ini')
    same(helper.lyrics_on(), True, 'no file')
    ini.write_text('[SkyLyrics]\nMode=off\nStyle=1\n')
    same(helper.lyrics_on(), False, 'off')
    ini.write_text('[SkyLyrics]\nMode=sky\n')
    os.utime(ini, (time.time() + 5,) * 2)
    same(helper.lyrics_on(), True, 'on again')
print('names and lookups ok')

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

# A site that does not answer: one line in the log, asked again 20 s later, the lyrics come in then.
records.clear()
answers = iter([OSError('no answer'), OSError('no answer'), '[00:01.00]late'])


def flaky(*_):
    a = next(answers)
    if isinstance(a, Exception):
        raise a
    return a


def until_lyrics(record):
    records.append(record)
    if record == 'E\t1' or len(records) > 400:
        raise BrokenPipeError()


helper.get_lyrics, helper.emit = flaky, until_lyrics
helper.player_state = lambda name: dict(name=name, title='song', artist='a', album='', status='Playing', pos=0, len=90000)
with patch.object(helper.subprocess, 'run'), patch.object(helper.time, 'sleep', lambda _: pause(.001)):
    assert helper.main() == 0
kinds = [r for r in records if not r.startswith('P\t')]
assert kinds == ['T\tsong\ta', 'E\t0', 'X\tlyrics: no answer', 'L\t1000\tlate\t', 'E\t1'], kinds
assert 150 < len(records) < 200, len(records)
print('second try ok')
