"""Builds the Fragile voice line tracking sheet (xlsx + csv) from the player's own installed game.

Reads Sam's player sentences (ds/entities/player/sentence/ds_player_sentence_resident and the sentence files it points
at) with tools/re/ds_archive.py, then writes one row per distinct Sam line: a short line ID, spoken or non-verbal,
the situation(s) that play it, the length, and empty status columns for contributors and moderators.

It writes NO dialogue text and no audio: only ids, flags, situation names/hashes and lengths. Output goes to
dist/voice-lines/ (git-ignored). Needs the type JSON for ds_archive (--types, see docs/game-data-index.md), openpyxl,
and the game installed.

    python tools/voicelines/build_sheet.py --types path/to/dsdc_types.json.gz [--game "C:/.../DEATH STRANDING DIRECTORS CUT"]
"""
import argparse, csv, json, os, re, statistics, struct, subprocess, sys, tempfile
from collections import defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
ARCH = os.path.join(ROOT, 'tools', 're', 'ds_archive.py')
GROUP = 'ds/entities/player/sentence/ds_player_sentence_resident'
STATUSES = ['No submission yet', 'Under review', 'Accepted (in mod)', 'Redo needed', 'Rejected']


def run(args, game, out):
    cmd = [sys.executable, ARCH] + (['--game', game] if game else []) + ['--out', out] + args
    r = subprocess.run(cmd, capture_output=True, text=True, encoding='utf8')
    if r.returncode:
        sys.exit(f'ds_archive failed: {r.stderr[-800:]}')
    return r.stdout


def decode(key, regex, types, game, out):
    return json.loads(run(['core', key, '--types', types, '--json', '--decode', regex], game, out))


def extract(key, game, out):
    txt = run(['extract', key], game, out)
    m = re.search(r'-> (.+\.core)\s*$', txt.strip(), re.M)
    return open(m.group(1).strip(), 'rb').read()


def crc32c_name(s):  # the engine's name hash: CRC32-C, init 0, no final xor, masked to 31 bits
    crc = 0
    for b in s.encode():
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ (0x82F63B78 if crc & 1 else 0)
    return crc & 0x7FFFFFFF


def known_names(exe):
    data = open(exe, 'rb').read()
    out = {}
    for m in re.finditer(rb'[A-Za-z][A-Za-z0-9_]{3,63}', data):
        s = m.group(0).decode()
        out.setdefault(crc32c_name(s), s)
    return out


def english_text(raw, obj):
    """First localised string of a LocalizedTextResource (u16 length incl. NUL, bytes, u16 pad), after the 16 byte GUID."""
    o = obj['offset'] + 12 + 16
    n = struct.unpack_from('<H', raw, o)[0]
    s = raw[o + 2:o + 2 + n].split(b'\0')[0].decode('utf8', 'replace')
    return s


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--types', required=True)
    ap.add_argument('--game', default=None)
    ap.add_argument('--outdir', default=os.path.join(ROOT, 'dist', 'voice-lines'))
    a = ap.parse_args()
    os.makedirs(a.outdir, exist_ok=True)
    work = tempfile.mkdtemp(prefix='voicelines_')

    print('reading the situation group ...')
    g = decode(GROUP, r'^(DSPlayerSentenceResource|DSSentenceSituationResource)$', a.types, a.game, work)
    ps = {x['guid']: x['fields'] for x in g if x['type'] == 'DSPlayerSentenceResource'}
    situations = [x['fields'] for x in g if x['type'] == 'DSSentenceSituationResource']

    print('reading the sentence files ...')
    files = sorted({f['SentenceResource']['path'] for f in ps.values()})
    sent = {}  # (path, guid) -> info
    for path in files:
        objs = decode(path, r'^(SentenceResource|LocalizedSimpleSoundResource|LocalizedTextResource)$', a.types, a.game, work)
        raw = extract(path, a.game, work)
        by = {(x['type'], x['guid']): x for x in objs if 'fields' in x}
        for (t, guid), x in by.items():
            if t != 'SentenceResource':
                continue
            f = x['fields']
            snd = by.get(('LocalizedSimpleSoundResource', (f.get('SimpleSound') or {}).get('guid')))
            txt = by.get(('LocalizedTextResource', (f.get('Text') or {}).get('guid')))
            lens = [v for v in (snd['fields']['LengthInSeconds'] if snd else []) if v > 0]
            spoken = bool(txt) and english_text(raw, txt) not in ('', '(none)')
            sent[(path, guid)] = {'length': statistics.median(lens) if lens else 0.0, 'spoken': spoken}

    print('resolving situation names ...')
    game = a.game or r'C:\Program Files (x86)\Steam\steamapps\common\DEATH STRANDING DIRECTORS CUT'
    names = known_names(os.path.join(game, 'ds.exe'))

    lines = {}  # (path, guid) -> row info
    sit_rows = []
    for s in situations:
        h = s['SituationStringHash']
        label = names.get(h) or f'Situation {h}'
        keys = []
        for c in s['ConditionalSentenceResources']:
            f = ps.get(c['guid'])
            if not f:
                continue
            k = (f['SentenceResource']['path'], f['SentenceResource']['guid'])
            if k not in sent:
                continue
            keys.append(k)
            r = lines.setdefault(k, {'situations': [], 'flags': set()})
            if label not in r['situations']:
                r['situations'].append(label)
            if f.get('IsNeedWaterVoice'): r['flags'].add('in water')
            if f.get('IsTiredVoice'): r['flags'].add('tired')
            if f.get('IsLongSentence'): r['flags'].add('long')
        sit_rows.append((label, sorted(set(keys))))

    ordered = sorted(lines, key=lambda k: (min(lines[k]['situations']).lower(), k[1]))
    rows = []
    for k in ordered:
        info, r = sent[k], lines[k]
        rows.append({
            'id': 'L-' + k[1][:8].upper(),
            'type': 'Spoken' if info['spoken'] else 'Non-verbal',
            'situation': ', '.join(r['situations']),
            'length': round(info['length'], 1),
            'notes': ', '.join(sorted(r['flags'])),
            'key': k,
        })
    print(f'{len(rows)} lines, {len(sit_rows)} situations, {sum(r["type"] == "Spoken" for r in rows)} spoken')

    # ---- csv (headers only for the columns people fill) ----
    cols = ['Line ID', 'Type', 'Situation', 'Length (s)', 'Status', 'Submitted by', 'Link / Discord post', 'Notes']
    with open(os.path.join(a.outdir, 'fragile-voice-lines.csv'), 'w', newline='', encoding='utf8') as fh:
        w = csv.writer(fh)
        w.writerow(cols)
        for r in rows:
            w.writerow([r['id'], r['type'], r['situation'], r['length'], STATUSES[0], '', '', r['notes']])

    # ---- xlsx ----
    from openpyxl import Workbook
    from openpyxl.styles import Alignment, Font, PatternFill
    from openpyxl.worksheet.datavalidation import DataValidation
    from openpyxl.formatting.rule import CellIsRule, FormulaRule
    wb = Workbook()
    head = PatternFill('solid', fgColor='1F5F6B'); hfont = Font(bold=True, color='FFFFFF')

    rm = wb.active; rm.title = 'Read me'
    for i, t in enumerate([
        'Stranded Together: Fragile voice lines',
        '',
        'Players who play Fragile have Sam\'s voice muted. This sheet lists every Sam voice line in the game and whether a Fragile replacement exists.',
        '',
        'How to help',
        '1. Filter the Lines tab by Status = "No submission yet" (and by Type or Situation to find lines you want to cover).',
        '2. Note the Line ID, then post your audio (an upload or a download link) in #voice-line-submissions on Discord with that ID.',
        '3. A moderator sets the Status and fills in who submitted it.',
        '',
        'Type: "Spoken" = Sam says words. "Non-verbal" = grunts, efforts, breathing, humming and similar sounds.',
        'Situation: what is happening in the game when Sam makes this sound (some are shared by several lines).',
        'Length: roughly how long the original is, in seconds. Try to stay close to it.',
        '',
        'The sheet holds no game dialogue or audio, only ids, categories and lengths.',
    ], 1):
        rm.cell(i, 1, t)
    rm['A1'].font = Font(bold=True, size=16); rm['A5'].font = Font(bold=True)
    rm.column_dimensions['A'].width = 120

    ws = wb.create_sheet('Lines')
    ws.append(cols)
    for r in rows:
        ws.append([r['id'], r['type'], r['situation'], r['length'], STATUSES[0], '', '', r['notes']])
    for c in ws[1]:
        c.fill, c.font = head, hfont
    for col, wdt in zip('ABCDEFGH', (13, 12, 44, 11, 20, 20, 36, 28)):
        ws.column_dimensions[col].width = wdt
    ws.freeze_panes = 'A2'
    ws.auto_filter.ref = f'A1:H{len(rows) + 1}'
    dv = DataValidation(type='list', formula1='"' + ','.join(STATUSES) + '"', allow_blank=False)
    ws.add_data_validation(dv); dv.add(f'E2:E{len(rows) + 1}')
    rng = f'E2:E{len(rows) + 1}'
    for text, color in (('Accepted (in mod)', 'C6EFCE'), ('Under review', 'FFEB9C'), ('Redo needed', 'F8CBAD'), ('Rejected', 'D9D9D9')):
        ws.conditional_formatting.add(rng, CellIsRule(operator='equal', formula=[f'"{text}"'], fill=PatternFill('solid', bgColor=color)))

    ss = wb.create_sheet('Situations')
    ss.append(['Situation', 'Lines', 'Spoken', 'Non-verbal', 'Accepted', 'Done %'])
    for c in ss[1]:
        c.fill, c.font = head, hfont
    n = len(rows) + 1
    for i, (label, keys) in enumerate(sorted(sit_rows, key=lambda t: t[0].lower()), 2):
        ss.append([label, None, None, None, None, None])
        q = f'"*{label}*"'
        ss.cell(i, 2, f'=COUNTIF(Lines!$C$2:$C${n},{q})')
        ss.cell(i, 3, f'=COUNTIFS(Lines!$C$2:$C${n},{q},Lines!$B$2:$B${n},"Spoken")')
        ss.cell(i, 4, f'=COUNTIFS(Lines!$C$2:$C${n},{q},Lines!$B$2:$B${n},"Non-verbal")')
        ss.cell(i, 5, f'=COUNTIFS(Lines!$C$2:$C${n},{q},Lines!$E$2:$E${n},"Accepted (in mod)")')
        ss.cell(i, 6, f'=IF(B{i}=0,0,E{i}/B{i})'); ss.cell(i, 6).number_format = '0%'
    for col, wdt in zip('ABCDEF', (40, 8, 9, 11, 10, 9)):
        ss.column_dimensions[col].width = wdt
    ss.freeze_panes = 'A2'; ss.auto_filter.ref = f'A1:F{len(sit_rows) + 1}'

    pg = wb.create_sheet('Progress')
    pg.append(['', 'Lines', 'Accepted', 'Done %'])
    for c in pg[1]:
        c.fill, c.font = head, hfont
    for r_i, (lab, cond) in enumerate((('All lines', None), ('Spoken', 'Spoken'), ('Non-verbal', 'Non-verbal')), 2):
        pg.cell(r_i, 1, lab)
        if cond:
            pg.cell(r_i, 2, f'=COUNTIF(Lines!$B$2:$B${n},"{cond}")')
            pg.cell(r_i, 3, f'=COUNTIFS(Lines!$B$2:$B${n},"{cond}",Lines!$E$2:$E${n},"Accepted (in mod)")')
        else:
            pg.cell(r_i, 2, f'=COUNTA(Lines!$A$2:$A${n})')
            pg.cell(r_i, 3, f'=COUNTIF(Lines!$E$2:$E${n},"Accepted (in mod)")')
        pg.cell(r_i, 4, f'=IF(B{r_i}=0,0,C{r_i}/B{r_i})'); pg.cell(r_i, 4).number_format = '0.0%'
    pg.cell(6, 1, 'Under review'); pg.cell(6, 2, f'=COUNTIF(Lines!$E$2:$E${n},"Under review")')
    pg.cell(7, 1, 'Redo needed'); pg.cell(7, 2, f'=COUNTIF(Lines!$E$2:$E${n},"Redo needed")')
    pg.column_dimensions['A'].width = 18

    wb.move_sheet('Progress', offset=-2)  # Read me, Progress, Lines, Situations
    path = os.path.join(a.outdir, 'fragile-voice-lines.xlsx')
    wb.save(path)
    print('wrote', path)


if __name__ == '__main__':
    main()
