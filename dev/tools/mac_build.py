# 맥에서 본체를 컴파일한다: python3 dev/tools/mac_build.py [프로그램]
#   아직은 어느 파일이 윈도우에 묶여 있는지 보는 데까지다. 소스를 고르는 규칙은 build.py 와 같다 (X.h 옆의 X.cpp 와 X_*.cpp)
import concurrent.futures, functools, os, pathlib, re, subprocess, sys
root = pathlib.Path(__file__).resolve().parents[2]; os.chdir(root)
S = pathlib.Path('src'); out = pathlib.Path('build/mac-obj'); out.mkdir(parents=True, exist_ok=True)
FLAGS = '-std=c++17 -O2 -DNDEBUG -DVK_NO_PROTOTYPES -isystem third_party/vulkan -isystem third_party/SDL3/include -Wall -Wno-unknown-pragmas -ferror-limit=0'.split()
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
    return list(seen)
def compile(c):
    r = subprocess.run(['clang++', *FLAGS, '-c', str(c), '-o', str(out / ('_'.join(c.parts[1:]) + '.o'))], capture_output=True, encoding='utf-8', errors='replace')
    return c, [l for l in r.stderr.splitlines() if ' error: ' in l]

todo = units(S / 'app' / f'{sys.argv[1] if len(sys.argv) > 1 else "client"}.cpp')
with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool: done = list(pool.map(compile, todo))
bad = sorted([(len(e), c.as_posix(), e) for c, e in done if e], reverse=True)
print(f'파일 {len(todo)}개 가운데 {len(bad)}개가 컴파일되지 않음, 오류 {sum(b[0] for b in bad)}개')
for n, c, e in bad: print(f'\n== {c} ({n})', *[l.split(' error: ')[0].split('/')[-1] + ' ' + l.split(' error: ')[1] for l in e[:12]], sep='\n')
sys.exit(bool(bad))
