#!/usr/bin/env python3
# SkyLyrics helper for Linux: started by libSDL3.so, talks over stdout (UTF-8, one record per line).
# Same records as helper.ps1:
#   T<tab>title<tab>artist    new track (empty title = nothing playing)
#   L<tab>ms<tab>text<tab>w   one lyric line; w = comma list of word start times (ms after the line start)
#   E<tab>count               end of the lyric block (0 = no lyrics found)
#   P<tab>positionMs<tab>0|1<tab>lengthMs  playback position, playing flag, song length (every 250 ms)
#   X<tab>message             error, logged by the library
#   U<tab>1<tab>version       a newer SkyLyrics is out (only with --update-mode 1/2, menu "Updates";
#                             Linux only tells, it never installs by itself)
# Now playing comes from MPRIS over the session D-Bus (gdbus from GLib), lyrics from own .lrc files
# first, then lrclib.net, NetEase and Kugou (title / artist / album / length only), cached in ~/.cache/skylyrics/lyrics.
# No cover art on Linux (yet). Python 3 standard library only.
from concurrent.futures import ThreadPoolExecutor
from tempfile import NamedTemporaryFile
import base64, hashlib, json, os, re, subprocess, sys, time, urllib.parse, urllib.request

UA = 'SkyLyrics/0.1'
out = open(sys.stdout.fileno(), 'w', encoding='utf-8', newline='\n', buffering=1, closefd=False)


def emit(s):
    out.write(s + '\n')


def clean(s):
    return re.sub(r'[\t\r\n]', ' ', s or '').strip()


# ---------------------------------------------------------------- MPRIS via gdbus
def gdbus(*args):
    try:
        r = subprocess.run(['gdbus', 'call', '--session', *args], capture_output=True, text=True, timeout=3)
    except (OSError, subprocess.SubprocessError):
        return ''   # a hung player must not stop the loop
    return r.stdout if r.returncode == 0 else ''


def gv_string(s, i):
    """GVariant text string literal at s[i] ('...' or "..."); returns (value, index after it)."""
    q, i, buf = s[i], i + 1, []
    while i < len(s) and s[i] != q:
        c = s[i]
        if c == '\\' and i + 1 < len(s):
            i += 1
            c = s[i]
            if c == 'u' and i + 4 < len(s):
                c, i = chr(int(s[i + 1:i + 5], 16)), i + 4
            elif c == 'U' and i + 8 < len(s):
                c, i = chr(int(s[i + 1:i + 9], 16)), i + 8
            else:
                c = {'n': '\n', 't': '\t', 'r': '\r'}.get(c, c)
        buf.append(c)
        i += 1
    return ''.join(buf), i + 1


def gv_field(text, key):
    """Value of 'key': <...> in GVariant text: a string, the first string of a list, or a number."""
    m = re.search(r"['\"]" + re.escape(key) + r"['\"]: <", text)
    if not m:
        return None
    i = m.end()
    if text.startswith('@as ', i):
        i += 4
    if i < len(text) and text[i] == '[':
        i += 1
    if i < len(text) and text[i] in '\'"':
        return gv_string(text, i)[0]
    n = re.match(r'(?:u?int\d+|double)?\s*(-?[\d.]+)', text[i:])
    return n.group(1) if n else None


def players():
    return re.findall(r"'(org\.mpris\.MediaPlayer2\.[^']+)'",
                      gdbus('--dest', 'org.freedesktop.DBus', '--object-path', '/org/freedesktop/DBus',
                            '--method', 'org.freedesktop.DBus.ListNames'))


def player_state(name):
    t = gdbus('--dest', name, '--object-path', '/org/mpris/MediaPlayer2',
              '--method', 'org.freedesktop.DBus.Properties.GetAll', 'org.mpris.MediaPlayer2.Player')
    if not t:
        return None
    num = lambda k: int(float(gv_field(t, k) or 0))
    return {'name': name, 'status': gv_field(t, 'PlaybackStatus') or '', 'title': clean(gv_field(t, 'xesam:title')),
            'artist': clean(gv_field(t, 'xesam:artist')), 'album': clean(gv_field(t, 'xesam:album')),
            'len': num('mpris:length') // 1000, 'pos': num('Position') // 1000}


MUSIC = re.compile(r'spotify|music|tidal|deezer|rhythmbox|clementine|strawberry|elisa|lollypop|audacious|vlc|cmus|mpd',
                   re.I)


def pick(states, prev):
    """A playing music player, then the one we follow while it plays, then any playing one, then stay."""
    playing = [s for s in states if s['status'] == 'Playing']
    for s in playing:
        if MUSIC.search(s['name']):
            return s
    for s in playing:
        if prev and s['name'] == prev:
            return s
    if playing:
        return playing[0]
    for s in states:
        if prev and s['name'] == prev:
            return s
    return states[0] if states else None


# ---------------------------------------------------------------- lyrics (same logic as helper.ps1)
def get_json(url):
    req = urllib.request.Request(url, headers={'User-Agent': UA})
    with urllib.request.urlopen(req, timeout=6) as r:
        return json.loads(r.read().decode('utf-8'))


esc = urllib.parse.quote


def core_title(t):
    t = re.sub(r'\s*[(\[][^)\]]*[)\]]', '', t)
    t = re.sub(r'(?i)\s+[-–]\s+.*\b(remaster(ed)?|version|edit|mix|live|mono|stereo)\b.*$', '', t)
    t = re.sub(r'(?i)\s+(feat\.?|ft\.?|featuring)\s+.*$', '', t)
    return t.strip()


def main_artist(a):
    a = re.sub(r'(?i)vevo$', '', re.sub(r'(?i)\s*-\s*topic$', '', a))
    return re.split(r'(?i)\s*(?:,|;|&|/|\bfeat\.?\s|\bft\.?\s|\bfeaturing\s)\s*', a)[0].strip()


def norm(s):
    return ''.join(c for c in s.lower() if c.isalnum())


def same_song(hit_title, hit_dur_s, core, dur_s):
    a, b = norm(core_title(hit_title or '')), norm(core)
    if not a or not b:
        return False
    if not (a == b or (len(a) >= 4 and a in b) or (len(b) >= 4 and b in a)):
        return False
    return not (dur_s > 0 and hit_dur_s > 0 and abs(hit_dur_s - dur_s) > 4)


def strip_credits(lrc, core):
    keep = []
    for line in re.split(r'\r?\n', lrc):
        m = re.match(r'^\[(\d+):(\d+(?:\.\d+)?)\](.*)$', line)
        if m and int(m.group(1)) * 60 + float(m.group(2)) < 40:
            txt = m.group(3).strip()
            if re.match(r'^[^:：]{1,30}\s*[:：]', txt) or (re.search(r'\s-\s', txt) and norm(core) in norm(txt)):
                continue
        keep.append(line)
    return '\n'.join(keep)


def timed_lines(lrc):
    return len(re.findall(r'(?m)^\[\d+:\d+(?:\.\d+)?\]\s*\S', lrc))


def from_lrclib(title, artist, album, dur_s, core, main):
    for url in (f'https://lrclib.net/api/get?track_name={esc(title)}&artist_name={esc(artist)}&album_name={esc(album)}&duration={dur_s}',
                f'https://lrclib.net/api/get?track_name={esc(core)}&artist_name={esc(main)}&duration={dur_s}'):
        try:
            hit = get_json(url)
            if hit.get('syncedLyrics'):
                return hit['syncedLyrics']
        except Exception:
            pass
    try:
        lst = get_json(f'https://lrclib.net/api/search?q={esc(main + " " + core)}')
    except Exception:
        lst = []
    ok = [h for h in lst if same_song(h.get('trackName'), float(h.get('duration') or 0), core, dur_s)]
    synced = sorted((h for h in ok if h.get('syncedLyrics')), key=lambda h: abs(float(h.get('duration') or 0) - dur_s))
    if synced:
        return synced[0]['syncedLyrics']
    plain = [h for h in ok if h.get('plainLyrics')]
    return '#plain\n' + plain[0]['plainLyrics'] if plain else None


def from_netease(dur_s, core, main):
    res = get_json(f'https://music.163.com/api/search/get?s={esc(main + " " + core)}&type=1&limit=10')
    songs = [s for s in (res.get('result') or {}).get('songs') or []
             if same_song(s.get('name'), float(s.get('duration') or 0) / 1000, core, dur_s)][:2]
    for song in songs:
        l = get_json(f'https://music.163.com/api/song/lyric?id={song["id"]}&lv=1')
        lrc = strip_credits(str((l.get('lrc') or {}).get('lyric') or ''), core)
        if timed_lines(lrc) >= 5:
            return lrc
    return None


def from_kugou(dur_s, core, main):
    d = f'&duration={dur_s * 1000}' if dur_s > 0 else ''
    res = get_json(f'https://lyrics.kugou.com/search?ver=1&man=yes&client=pc&keyword={esc(main + " - " + core)}{d}')
    cands = [c for c in res.get('candidates') or []
             if same_song(c.get('song'), float(c.get('duration') or 0) / 1000, core, dur_s)][:2]
    for c in cands:
        dl = get_json(f'https://lyrics.kugou.com/download?ver=1&client=pc&id={c["id"]}&accesskey={c["accesskey"]}&fmt=lrc&charset=utf8')
        if not dl.get('content'):
            continue
        lrc = strip_credits(base64.b64decode(dl['content']).decode('utf-8', 'replace'), core)
        if timed_lines(lrc) >= 5:
            return lrc
    return None


cache_dir = os.path.join(os.environ.get('XDG_CACHE_HOME') or os.path.expanduser('~/.cache'), 'skylyrics', 'lyrics')
misses = set()


# The player's own .lrc files ("Artist - Title.lrc" or "Title.lrc"), next to settings.ini; used first.
my_dir = os.path.join(os.environ.get('XDG_CONFIG_HOME') or os.path.expanduser('~/.config'), 'skylyrics', 'my-lyrics')


def from_my_folder(title, artist):
    try:
        os.makedirs(my_dir, exist_ok=True)
        files = {norm(f[:-4]): f for f in os.listdir(my_dir) if f.lower().endswith('.lrc')}
    except OSError:
        return None
    for n in (norm(f'{artist} - {title}'), norm(f'{main_artist(artist)} - {core_title(title)}'), norm(title), norm(core_title(title))):
        if n and n in files:
            with open(os.path.join(my_dir, files[n]), encoding='utf-8-sig', errors='replace') as f:
                text = f.read()
            return text if timed_lines(text) else '#plain\n' + text
    return None


def get_lyrics(title, artist, album, dur_s):
    mine = from_my_folder(title, artist)
    if mine:
        return mine
    key = hashlib.sha1(f'{artist}|{title}|{album}'.encode('utf-8')).hexdigest()
    path = os.path.join(cache_dir, key + '.lrc')
    if os.path.exists(path):
        with open(path, encoding='utf-8') as f:
            return f.read()
    if key in misses:
        return None
    core, main = core_title(title), main_artist(artist)
    # Browser videos: "Artist - Song (Official Video)" by a channel name.
    m = re.match(r'^(.+?)\s+[-–]\s+(.+)$', title)
    if m and (norm(artist) == '' or norm(main) in norm(m.group(1)) or norm(m.group(1)) in norm(main)
              or re.search(r'(?i)vevo$|topic$', artist)):
        main, core = main_artist(m.group(1)), core_title(m.group(2))
    core = core or title
    text = plain = None
    for source in (lambda: from_lrclib(title, artist, album, dur_s, core, main),
                   lambda: from_netease(dur_s, core, main), lambda: from_kugou(dur_s, core, main)):
        try:
            text = source()
        except Exception:
            text = None
        if text and text.startswith('#plain'):
            plain, text = text, None
        if text:
            break
    text = text or plain
    if not text:
        misses.add(key)
        return None
    os.makedirs(cache_dir, exist_ok=True)
    with NamedTemporaryFile(mode='w', dir=cache_dir, encoding='utf-8', delete=False) as f:
        f.write(text)
    os.replace(f.name, path)
    return text


def to_ms(mn, sec):
    return int((int(mn) * 60 + float(sec)) * 1000)


def lyric_rows(text, dur_ms):
    rows = []
    if text and text.startswith('#plain'):
        plain = [clean(x) for x in text[6:].split('\n') if clean(x)]
        span = max(dur_ms, 60000) * 0.9
        rows = [(int(dur_ms * 0.05 + span * i / len(plain)), t, '') for i, t in enumerate(plain)]
    elif text:
        for line in text.split('\n'):
            tags = list(re.finditer(r'\[(\d+):(\d+(?:\.\d+)?)\]', line))
            if not tags:
                continue
            raw = line[tags[-1].end():]
            body = clean(re.sub(r'<\d+:\d+(\.\d+)?>', '', raw))
            line_ms = to_ms(*tags[0].groups())
            # Enhanced LRC: "<mm:ss.xx>word <mm:ss.xx>word" gives the time of each word.
            word_ms, prev_space = [], True
            for seg in re.finditer(r'<(\d+):(\d+(?:\.\d+)?)>([^<]*)', raw):
                st = seg.group(3)
                if prev_space and st.strip():
                    word_ms.append(to_ms(seg.group(1), seg.group(2)))
                if st.strip():
                    prev_space = bool(re.search(r'\s$', st))
                elif st:
                    prev_space = True
            words = body.split()
            rel = ','.join(str(max(0, t - line_ms)) for t in word_ms) if word_ms and len(word_ms) == len(words) else ''
            for t in tags:
                rows.append((to_ms(*t.groups()), body, rel))
    rows.sort(key=lambda r: r[0])
    return rows


def send_lyrics(text, dur_ms):
    rows = lyric_rows(text, dur_ms)
    for ms, t, w in rows:
        emit(f'L\t{ms}\t{t}\t{w}')
    emit(f'E\t{len(rows)}')


# ---------------------------------------------------------------- update check (opt-in, tell only)
def vtuple(s):
    try:
        return tuple(int(x) for x in s.strip().lstrip('v').split('.'))
    except ValueError:
        return None


def check_update(version):
    d = os.path.join(os.environ.get('XDG_CACHE_HOME') or os.path.expanduser('~/.cache'), 'skylyrics')
    os.makedirs(d, exist_ok=True)
    stamp = os.path.join(d, 'last-update-check')
    if os.path.exists(stamp) and time.time() - os.path.getmtime(stamp) < 6 * 3600:
        return
    with open(stamp, 'w') as f:
        f.write(str(int(time.time())))
    have = vtuple(version)
    tag = str(get_json('https://api.github.com/repos/jesuisjoszi/SkyLyrics/releases/latest').get('tag_name', '')).lstrip('v')
    new = vtuple(tag)
    if have and new and new > have:
        return tag


def arg(name, default):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv[:-1] else default


# ---------------------------------------------------------------- main loop
def main():
    parent = int(arg('--parent-pid', 0))
    update_mode = int(arg('--update-mode', 0))
    version = arg('--version', '')
    try:
        subprocess.run(['gdbus', 'help'], capture_output=True, timeout=3)
    except Exception:
        emit('X\tgdbus not found (install the glib2 / libglib2.0-bin package)')
        return 1
    workers = ThreadPoolExecutor(max_workers=2)
    lyrics = update = None
    key, follow, cur, tick, pos_at = None, None, None, 0, 0.0
    while True:
        try:
            if parent and tick % 8 == 0 and os.getppid() != parent:
                return 0   # the game is gone
            if update_mode > 0 and tick == 240:   # ~1 min after start, once
                update = workers.submit(check_update, version)
            if update and update.done():
                try:
                    task, update = update, None
                    tag = task.result()
                    if tag:
                        emit(f'U\t1\t{tag}')
                except Exception as e:   # network errors are OSError too: never let them end the helper
                    emit('X\tupdate check: ' + clean(str(e)))
            if tick % 4 == 0:   # every second: who plays what
                states = [s for s in (player_state(n) for n in players()) if s]
                cur = pick(states, follow)
                follow = cur['name'] if cur else follow
                pos_at = time.monotonic()
                if not cur or not cur['title']:
                    if key != '':
                        if lyrics:
                            lyrics.cancel()
                            lyrics = None
                        key = ''
                        emit('T\t\t')
                        emit('E\t0')
                elif f"{cur['artist']}|{cur['title']}|{cur['album']}" != key:
                    key = f"{cur['artist']}|{cur['title']}|{cur['album']}"
                    emit(f"T\t{cur['title']}\t{cur['artist']}")
                    if lyrics:
                        lyrics.cancel()
                    lyrics = workers.submit(get_lyrics, cur['title'], cur['artist'], cur['album'], cur['len'] // 1000)
                    duration = cur['len']
            if lyrics and lyrics.done():
                task, lyrics = lyrics, None
                try:
                    text = task.result()
                except Exception as exc:
                    emit('X\tlyrics: ' + clean(str(exc)))
                    text = None
                send_lyrics(text, duration)
            if cur and cur['title']:
                playing = cur['status'] == 'Playing'
                pos = cur['pos'] + ((time.monotonic() - pos_at) * 1000 if playing else 0)
                if cur['len'] > 0:
                    pos = min(pos, cur['len'])
                emit(f"P\t{int(max(pos, 0))}\t{int(playing)}\t{max(cur['len'], 0)}")
            else:
                emit('P\t0\t0')
        except OSError:   # broken pipe: the game closed
            return 0
        except Exception as e:
            cur = None
            try:
                emit('X\t' + clean(str(e)))
            except OSError:
                return 0
            time.sleep(2)
        time.sleep(0.25)
        tick += 1


if __name__ == '__main__':
    sys.exit(main() or 0)
