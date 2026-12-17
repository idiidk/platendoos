# Makes the patcher's screenshots that show its options (website/docs/public/img/patcher-ready.webp, patcher-win.webp):
# ui/patcher.html as the public edition has it (private blocks stripped), with a made-up "ready to install" state
# and the public edition's mod list, drawn by headless Chrome at 580x640, 2x, and scaled to 870 wide.
#   python3 -I website/scripts/patcher_shots.py [version, default: the newest in CHANGELOG.md]
# (needs Google Chrome and cwebp; patcher-done.webp, which shows no options, was made by hand the same way)
import json, os, re, shutil, subprocess, sys, tempfile

here = os.path.dirname(os.path.abspath(__file__))
repo = os.path.dirname(os.path.dirname(here))
out = os.path.join(here, '..', 'docs', 'public', 'img')
chrome = '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome'
version = sys.argv[1] if len(sys.argv) > 1 else re.search(r'^## (\d+\.\d+\.\d+)', open(os.path.join(repo, 'CHANGELOG.md')).read(), re.M).group(1)

def run(args, **kw):
    return subprocess.run(args, capture_output=True, text=True, check=True, **kw).stdout

html = run(['python3', '-I', os.path.join(repo, 'tools/build/strip_private.py'), '-'], input=open(os.path.join(repo, 'ui/patcher.html')).read())
gen = run(['python3', '-I', os.path.join(repo, 'tools/build/patcher_gen.py'), repo], env=dict(os.environ, RBM_EDITION='public'))
mods = re.findall(r'^\s*\{"([^"]+)", "((?:[^"\\]|\\.)*)", (true|false), (true|false),', gen, re.M)  # name, summary, mac, win

def state(mac):
    app = '/Applications/rekordbox 7/rekordbox.app' if mac else 'C:\\Program Files\\rekordbox\\rekordbox 7.3.0\\rekordbox.exe'
    notes = ['rekordbox 7.3.0 ' + app, 'rekordbox 7.3.0: every mod was run on it',
             'Hook sites: 143 of 143 found' if mac else 'Table: addresses for this build found',
             'Mods: librbmods.dylib, models and windows (231 MB)' if mac else 'Mods: rbmods.dll, models and windows',
             'Disk space: 182.4 GB free' if mac else 'Disk space: 120.0 GB free']
    return {'platform': 'macOS' if mac else 'Windows', 'patcher': version, 'found': True, 'app': app, 'version': '7.3.0', 'build': '',
            'tested': True, 'supported': True, 'problem': '', 'dest': '', 'installed': False, 'phase': 'ready', 'error': '', 'job': 'install',
            'made': '', 'sources': [{'app': app, 'version': '7.3.0'}], 'canPortable': True, 'portableProblem': '', 'flx4': True, 'desktop': True, 'takeData': True, 'takeLogin': True, 'slim': mac, 'slimFor': 'Apple Silicon' if mac else '', 'off': [],
            'notes': [{'state': 'ok', 'label': '', 'detail': n} for n in notes],
            'mods': [{'state': 'ok' if (m if mac else w) == 'true' else 'off', 'label': name, 'detail': summary.replace('\\"', '"')}
                     for name, summary, m, w in mods],
            'progress': 0, 'steps': []}

with tempfile.TemporaryDirectory() as tmp:
    for f in ('common.js', 'common.css'):
        shutil.copy(os.path.join(repo, 'ui', f), tmp)
    for name, mac in (('patcher-ready', True), ('patcher-win', False)):
        page = html.replace('</body>', '<script>window.addEventListener("load",function(){rbm.onState(' + json.dumps(state(mac)) + ');});</script></body>')
        open(os.path.join(tmp, name + '.html'), 'w').write(page)
        png = os.path.join(tmp, name + '.png')
        subprocess.run([chrome, '--headless=new', '--disable-gpu', '--hide-scrollbars', '--window-size=580,640', '--force-device-scale-factor=2',
                        '--screenshot=' + png, 'file://' + os.path.join(tmp, name + '.html')], capture_output=True, check=True)
        subprocess.run(['cwebp', '-quiet', '-q', '88', '-resize', '870', '0', png, '-o', os.path.join(out, name + '.webp')], check=True)
        print(name + '.webp')
