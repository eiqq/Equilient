# 맥에서 본체를 컴파일한다: python3 dev/tools/mac_build.py [프로그램]
#   소스를 고르는 규칙은 build.py 와 같다 (X.h 옆의 X.cpp 와 X_*.cpp)
#   윈도우판이 먼저다. 윈도우의 소스는 고치지 않고, build/mac-src 에 베껴 mac_patch.py 에 적은 곳만 바꾼 것을 컴파일한다. src/mac/shim 이 윈도우의 헤더를 대신하고, src/mac/<이름>.cpp 나 .mm 이 있으면 src/<이름>.cpp 대신 그것이 들어간다
import concurrent.futures, functools, os, pathlib, re, subprocess, sys
import shutil
root = pathlib.Path(__file__).resolve().parents[2]; os.chdir(root)
sys.path.insert(0, str(root / 'dev/tools')); from mac_patch import CUT, EVERY, PATCH
copy = root / 'build/mac-src'; shutil.rmtree(copy, ignore_errors=True); shutil.copytree(root / 'src', copy / 'src'); os.symlink(root / 'third_party', copy / 'third_party')
for f in (copy / 'src').rglob('*'):
    if f.suffix not in ('.cpp', '.h') or 'mac' in f.relative_to(copy / 'src').parts: continue
    was = text = f.read_bytes().decode('utf-8').replace('\r\n', '\n')
    for a, b in EVERY: text = re.sub(a, b, text)
    for a, b in PATCH.get(f.relative_to(copy / 'src').as_posix(), []):
        if text.count(a) != 1: sys.exit(f'{f.name}: 바꿀 글이 {text.count(a)}번 나옴: {a[:70]!r}')
        text = text.replace(a, b)
    for a, b, new in CUT.get(f.relative_to(copy / 'src').as_posix(), []):
        if text.count(a) != 1 or b not in text[text.index(a):]: sys.exit(f'{f.name}: 도려낼 자리가 없음: {a[:70]!r}')
        at = text.index(a); text = text[:at] + new + text[text.index(b, at) + len(b):]
    f.write_bytes(text.encode('utf-8'))
for v in ('data',):  # 게임에서 뽑은 표는 저장소에 없다. 소스에 통째로 들어가는 것만 빈 것으로 두고, 나눠 줄 것을 만들 때 진짜를 넣는다
    spawn = copy / v / 'detail_spawn_ids.tsv'; spawn.parent.mkdir(exist_ok=True); real = root / 'data/detail_spawn_ids.tsv'
    spawn.write_bytes(real.read_bytes() if real.exists() else b'G("", 0)\nL("", 0)\n')
os.chdir(copy)
S = pathlib.Path('src'); out = root / 'build/mac-obj'; out.mkdir(parents=True, exist_ok=True)
FLAGS = '-std=c++17 -fobjc-arc -mmacosx-version-min=12.0 -O2 -DNDEBUG -DVK_NO_PROTOTYPES -isystem third_party/vulkan -isystem third_party/SDL3/include -I src/mac/shim -include src/mac/shim/prefix.h -Wall -Wno-unknown-pragmas -Wno-format -ferror-limit=0'.split()
norm = lambda p: pathlib.Path(os.path.normpath(p))

@functools.lru_cache(None)
def headers(path):
    seen, todo = set(), [path]
    while todo:
        p = todo.pop(); text = p.read_text(encoding='utf-8', errors='replace') if p.exists() else ''
        for m in re.findall(r'^\s*#\s*include\s+"([^"]+)"', text, re.M):
            h = norm(p.parent / m)
            if h.exists() and h not in seen: seen.add(h); todo += [h] if h.parts[0] == 'src' else []
    return seen
def needs(c):
    more = set(S.glob('addons/*/*.cpp')) if c == S / 'addons/addons.cpp' else set()
    for h in headers(c):
        if h.parts[0] == 'src': more |= {p for p in [h.with_suffix('.cpp'), *h.parent.glob(h.stem + '_*.cpp')] if p.exists() and not p.stem.endswith('_verify')}
    return more
def units(main):
    seen, todo = {}, [main]
    while todo:
        c = todo.pop()
        if c not in seen: seen[c] = True; todo += sorted(needs(c))
    mine = {p.stem: p for p in (S / 'mac').glob('*') if p.suffix in ('.cpp', '.mm')}
    return [mine.pop(c.stem, c) if c.parent.name != 'app' else c for c in list(seen)] + [p for p in mine.values() if not (S / f'{p.stem}.cpp').exists() and not list(S.glob(f'addons/**/{p.stem}.cpp'))]
def compile(c):
    r = subprocess.run(['clang++', *FLAGS, '-c', str(c), '-o', str(out / ('_'.join(c.parts[1:]) + '.o'))], capture_output=True, encoding='utf-8', errors='replace')
    return c, [l for l in r.stderr.splitlines() if ' error: ' in l]

todo = units(S / 'app' / f'{sys.argv[1] if len(sys.argv) > 1 else "client"}.cpp')
with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool: done = list(pool.map(compile, todo))
bad = sorted([(len(e), c.as_posix(), e) for c, e in done if e], reverse=True)
print(f'파일 {len(todo)}개 가운데 {len(bad)}개가 컴파일되지 않음, 오류 {sum(b[0] for b in bad)}개')
for n, c, e in bad: print(f'\n== {c} ({n})', *[l.split(' error: ')[0].split('/')[-1] + ' ' + l.split(' error: ')[1] for l in e[:12]], sep='\n')
sys.exit(bool(bad))
