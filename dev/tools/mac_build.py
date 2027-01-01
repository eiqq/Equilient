# 맥에서 본체를 컴파일한다: python3 dev/tools/mac_build.py [프로그램]
#   소스를 고르는 규칙은 build.py 와 같다 (X.h 옆의 X.cpp 와 X_*.cpp)
#   윈도우판이 먼저다. 윈도우의 소스는 고치지 않고, build/mac-src 에 베껴 아래의 PATCH 만 바꾼 것을 컴파일한다. src/mac/shim 이 윈도우의 헤더를 대신하고, src/mac/<이름>.cpp 나 .mm 이 있으면 src/<이름>.cpp 대신 그것이 들어간다
import concurrent.futures, functools, os, pathlib, re, subprocess, sys
import shutil
root = pathlib.Path(__file__).resolve().parents[2]; os.chdir(root)
EVERY = [(r'\.native\(\)', '.wstring()')]  # 맥의 fs::path 는 안에 char 를 든다
PATCH = {  # 파일: [(윈도우의 글, 맥의 글)]. 윈도우의 소스가 바뀌어 맞지 않으면 여기서 멈춘다
    'gpu.h': [('class RenderPass {\npublic:\n    struct Color { const Texture* texture = nullptr; std::optional<std::array<float, 4>> clear; };\n    struct Depth { const Texture* texture = nullptr; std::optional<float> clear; };\n',
               'struct PassColor { const Texture* texture = nullptr; std::optional<std::array<float, 4>> clear; };\nstruct PassDepth { const Texture* texture = nullptr; std::optional<float> clear; };\nclass RenderPass {\npublic:\n    using Color = PassColor;\n    using Depth = PassDepth;\n')],
}
copy = root / 'build/mac-src'; shutil.rmtree(copy, ignore_errors=True); shutil.copytree(root / 'src', copy / 'src'); os.symlink(root / 'third_party', copy / 'third_party')
for f in (copy / 'src').rglob('*'):
    if f.suffix not in ('.cpp', '.h') or 'mac' in f.relative_to(copy / 'src').parts: continue
    was = text = f.read_bytes().decode('utf-8').replace('\r\n', '\n')
    for a, b in EVERY: text = re.sub(a, b, text)
    for a, b in PATCH.get(f.relative_to(copy / 'src').as_posix(), []):
        if text.count(a) != 1: sys.exit(f'{f.name}: 바꿀 글이 {text.count(a)}번 나옴: {a[:70]!r}')
        text = text.replace(a, b)
    f.write_bytes(text.encode('utf-8'))
os.chdir(copy)
S = pathlib.Path('src'); out = root / 'build/mac-obj'; out.mkdir(parents=True, exist_ok=True)
FLAGS = '-std=c++17 -O2 -DNDEBUG -DVK_NO_PROTOTYPES -isystem third_party/vulkan -isystem third_party/SDL3/include -I src/mac/shim -include src/mac/shim/prefix.h -Wall -Wno-unknown-pragmas -Wno-format -ferror-limit=0'.split()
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
    return [mine.pop(c.stem, c) if c.parent.name != 'app' else c for c in seen] + [p for p in mine.values() if p.stem == 'win']
def compile(c):
    r = subprocess.run(['clang++', *FLAGS, '-c', str(c), '-o', str(out / ('_'.join(c.parts[1:]) + '.o'))], capture_output=True, encoding='utf-8', errors='replace')
    return c, [l for l in r.stderr.splitlines() if ' error: ' in l]

todo = units(S / 'app' / f'{sys.argv[1] if len(sys.argv) > 1 else "client"}.cpp')
with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool: done = list(pool.map(compile, todo))
bad = sorted([(len(e), c.as_posix(), e) for c, e in done if e], reverse=True)
print(f'파일 {len(todo)}개 가운데 {len(bad)}개가 컴파일되지 않음, 오류 {sum(b[0] for b in bad)}개')
for n, c, e in bad: print(f'\n== {c} ({n})', *[l.split(' error: ')[0].split('/')[-1] + ' ' + l.split(' error: ')[1] for l in e[:12]], sep='\n')
sys.exit(bool(bad))
