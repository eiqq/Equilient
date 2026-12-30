# Prepares what a build needs and this repository does not contain. All of it comes from your own copy of Minecraft: Java Edition.
#   python dev/tools/setup.py [path to .minecraft]
# It takes the libraries the game ships with (SDL, shaderc, FreeType, OpenAL Soft) and the default assets out of the official
# installation, and runs the game's own classes to write the tables in data/: block properties, menus, mob shapes and so on.
# It does this for 26.3 in this folder and for the others in versions/. The tables of 26.4.1 are those of 26.4 except for the version numbers.
import hashlib, json, os, pathlib, re, shutil, subprocess, sys, time, zipfile
root = pathlib.Path(__file__).resolve().parents[2]; os.chdir(root)
game = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(os.environ['APPDATA']) / '.minecraft').absolute(); found = {}
def used(l): return all(r['action'] == 'allow' and r.get('os', {}).get('name', 'windows') == 'windows' or r['action'] == 'disallow' and r.get('os', {}).get('name') != 'windows' for r in l.get('rules', []))
for v, home in (('26.3', root), ('26.4', root / 'versions/26.4'), ('26.4.1', root / 'versions/26.4.1')):
    jar, info = (game / f'versions/{v}/{v}.{x}' for x in ('jar', 'json'))
    want = dict(l.split('\t')[:2] for l in (home / 'dev/version.tsv').read_text(encoding='utf-8').splitlines())['jar']
    if not jar.exists() or not info.exists(): sys.exit(f'{jar} not found. Install {v} with the official launcher and start it once.')
    if hashlib.sha1(jar.read_bytes()).hexdigest() != want: sys.exit(f'{jar} is not the original {v} client.')
    version = json.loads(info.read_text(encoding='utf-8'))
    found[v] = home, jar, [game / 'libraries' / l['downloads']['artifact']['path'] for l in version['libraries'] if used(l) and not l['name'].endswith(('-arm64', '-x86'))], version['assetIndex']['id']

# ---- Java 25: the tables are written by running small programs together with the game's classes ----
java = next((j for j in (pathlib.Path(os.environ['JAVA_HOME']) / 'bin/java.exe' if os.environ.get('JAVA_HOME') else None, shutil.which('java'), *sorted(pathlib.Path('C:/Program Files').glob('*/jdk-25*/bin/java.exe'))) if j and re.search(r'version "25', subprocess.run([j, '-version'], capture_output=True, encoding='utf-8', errors='replace').stderr)), None)
if not java: sys.exit('JDK 25 not found. Install it and set JAVA_HOME.')

# ---- libraries ----
N = pathlib.Path('dev/natives'); N.mkdir(parents=True, exist_ok=True)
shutil.copyfile('third_party/webview2/WebView2Loader.dll', N / 'WebView2Loader.dll')
for module, dll in (('sdl', 'SDL3'), ('shaderc', 'shaderc'), ('freetype', 'freetype'), ('openal', 'OpenAL')):
    source = next(p for p in found['26.3'][2] if p.name.startswith(f'lwjgl-{module}-') and p.name.endswith('natives-windows.jar')); (N / f'{dll}.dll').write_bytes(zipfile.ZipFile(source).read(f'windows/x64/org/lwjgl/{module}/{dll}.dll'))
from msvc import VC, env
names = re.findall(r'^\s+\d+\s+[0-9A-F]+\s+[0-9A-F]{8}\s+(SDL_\w+)', subprocess.run([VC / 'bin/Hostx64/x64/dumpbin.exe', '/exports', N / 'SDL3.dll'], env=env, capture_output=True, encoding='utf-8', errors='replace').stdout, re.M)
(N / 'SDL3.def').write_text('LIBRARY SDL3\nEXPORTS\n' + ''.join(f'    {n}\n' for n in names)); subprocess.run([VC / 'bin/Hostx64/x64/lib.exe', '/nologo', '/machine:x64', f'/def:{N / "SDL3.def"}', f'/out:{N / "SDL3.lib"}'], env=env, check=True, stdout=subprocess.DEVNULL)

# ---- default assets and tables ----
STEPS = ['Registries data', 'Blocks data/blocks.tsv', 'BlockPhysics data/block_physics.tsv', 'Items data/item_components.tsv', 'Entities data/entities.tsv', 'EntityModels data/entity_models.bin build/entity_layers.tsv', 'Menus --tables', 'Overlays --tables', 'WorldOptions --tables',
         'Lobby --options data', 'BucketSounds data/bucket_sounds.tsv', 'Particles build/particles/oracle.tsv data/particles.tsv', 'Sight data/sight_effects.tsv build/sight/answers.tsv', 'BlockEntityRender build/block_entities/oracle.tsv data/block_entity_render.tsv',
         'Effects build/effects/effects.tsv', 'InteractionUse build/uses tables', 'Interaction build/interaction', 'Containers --tables', 'Details']
for v, (home, jar, libraries, index) in found.items():
    os.makedirs(home / 'build/lwjgl', exist_ok=True); os.makedirs(home / 'data', exist_ok=True); os.chdir(home); A = pathlib.Path('dev/ref/vanilla'); classes = ';'.join(map(str, [jar, *libraries]))
    with zipfile.ZipFile(jar) as z: z.extractall(A, [n for n in z.namelist() if n.startswith('assets/') or n == 'version.json'])
    for name, text in (('client', str(jar)), ('assets', f"{game / 'assets'}\t{index}"), ('packs', f'Vanilla\t{A.resolve()}')): pathlib.Path(f'dev/{name}.txt').write_text(text.replace('\\', '/') + '\n', encoding='utf-8')
    if v == '26.4.1': shutil.copytree(root / 'versions/26.4/data', 'data', dirs_exist_ok=True); STEPS = ['Overlays --tables']
    for i, step in enumerate(STEPS, 1):
        name, *args = step.split(); begin = time.time(); tool = next(f for f in (root / f'dev/tools/oracle/{v[:4]}/{name}.java', root / f'dev/tools/oracle/{name}.java') if f.exists())
        for a in args: (pathlib.Path(a).parent if '.' in pathlib.Path(a).name else pathlib.Path(a if '/' in a else '.')).mkdir(parents=True, exist_ok=True)
        r = subprocess.run([java, '-Xmx1500M', '-cp', classes, '-Dfile.encoding=UTF-8', '-Dstdout.encoding=UTF-8', '-Dorg.lwjgl.system.SharedLibraryExtractPath=build/lwjgl', str(tool), *args], capture_output=True, encoding='utf-8', errors='replace', creationflags=0x4000)
        if r.returncode: print(r.stdout[-1500:], r.stderr[-3000:]); sys.exit(f'{name} failed')
        print(f'{v} [{i}/{len(STEPS)}] {name} {time.time() - begin:.0f} s', flush=True)
print('Ready. Next: python dev/tools/dist.py')
