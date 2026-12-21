"""Build a disk index from GameTDB English XML zips and OpenVGDB SQLite.
Usage: python3 tools/game-info.py gc.zip ps3.zip openvgdb.sqlite
"""
import collections
import html
import pathlib
import re
import sqlite3
import sys
import xml.etree.ElementTree as ET
import zipfile

def clean(text):
    return ' '.join(html.unescape(re.sub('<[^>]+>', ' ', text or '')).split())

def key(system, name):
    base = re.split(r' \(| \[', name or '')[0].lower()
    return system + '/' + re.sub('[^a-z0-9]', '', base)

def bucket(name):
    value = 0
    for ch in name.encode():
        value = (value * 33 + ch) % 256
    return value

def build(gc, ps3, db):
    records = {}
    serials = {}
    for path, system in [(gc,'GameCube'), (ps3,'PS3')]:
        with zipfile.ZipFile(path) as z:
            data = ET.fromstring(z.read(z.namelist()[0]))
        for g in data.findall('game'):
            if g.findtext('type') != system:
                continue
            serial = g.findtext('id')
            loc = g.find("locale[@lang='EN']")
            if loc is None:
                continue
            row = [g.findtext('genre'), loc.findtext('synopsis'), g.findtext('developer'), 'GameTDB']
            serials[serial] = row
            if system == 'PS3':
                records[key(system, serial)] = row
            title = key(system, loc.findtext('title'))
            if title not in records or not records[title][1]:
                records[title] = row
    with sqlite3.connect('file:' + db + '?mode=ro', uri=True) as conn:
        for num, serial, filename, genre, desc, studio in conn.execute("""
            select systemID,romSerial,romExtensionlessFileName,releaseGenre,releaseDescription,releaseDeveloper
            from ROMS join RELEASES using(romID) where systemID in (22,38,39)
            order by romFileName like '%(USA)%' """):
            system = {22:'GameCube',38:'PS1',39:'PSP'}[num]
            if not filename:
                continue
            name = key(system, filename)
            tdb = serials.get(serial, records.get(name, [None]*4))
            old = records.get(name, [None]*4)
            row = [genre or tdb[0] or old[0], desc or tdb[1] or old[1],
                   studio or tdb[2] or old[2], 'OpenVGDB + GameTDB' if num == 22 else 'OpenVGDB']
            records[name] = row
    out = pathlib.Path('assets/info')
    out.mkdir(exist_ok=True)
    groups = collections.defaultdict(list)
    for name, (genre, desc, studio, source) in sorted(records.items()):
        if not (genre or desc or studio) or name.endswith('/'):
            continue
        synopsis = clean(desc)
        if len(synopsis) > 1100:
            synopsis = synopsis[:1100].rsplit(' ', 1)[0] + '...'
        groups[bucket(name)].append('\t'.join([name, clean(genre).replace(',', ', '), synopsis, clean(studio), source])+'\n')
    for i in range(256):
        (out / f'{i}.tsv').write_text(''.join(groups[i]), encoding='utf8')
    print(sum(map(len,groups.values())), 'records', max(p.stat().st_size for p in out.glob('*.tsv')), 'largest bucket')

if __name__ == '__main__':
    build(*sys.argv[1:])
