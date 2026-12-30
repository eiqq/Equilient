# build.sh 의 몸통. 프로그램이 실제로 끌어 쓰는 소스만, 바뀐 것만 다시 컴파일한다.
# /MT: 다른 PC 에 VC++ 런타임이 없어도 exe 하나로 켜지게.
# /DNDEBUG: 라이브러리의 assert 는 이 PC 의 폴더 이름을 exe 에 적어 넣는다. 끈다
# 규칙: 소스가 포함한 헤더 X.h 옆에 X.cpp(와 X_*.cpp)가 있으면 그것도 함께 컴파일해 링크한다.
import concurrent.futures, contextlib, functools, msvcrt, os, pathlib, re, subprocess, sys, tempfile, time
root = pathlib.Path(__file__).resolve().parents[2]; os.chdir(root)
from msvc import KIT, V, VC, env
try: import quiet
except ImportError: quiet = type('', (), {'wait': staticmethod(lambda **_: None), 'playing': staticmethod(lambda: False)})  # 공개 저장소에는 없다
FLAGS = ('/nologo /std:c++17 /O2 /DNDEBUG /EHsc /MT /W4 /permissive- /utf-8 /DVK_NO_PROTOTYPES /external:I third_party/vulkan /external:I third_party/SDL3/include '
         '/external:W0 /experimental:external').split()
# MCV=26.4.1: 그 버전의 본체로 빌드한다 (src/version.h). 정하지 않으면 26.3. 결과와 중간 파일은 버전마다 따로 둔다
MCV = os.environ.get('MCV', ''); FLAGS += [f'/DMC={sum(int(x) * k for x, k in zip(MCV.split("."), (10000, 100, 1)))}'] if MCV else []
out = pathlib.Path(os.environ.get('OUT', 'build')); obj = out / f'obj{"-" * bool(MCV)}{MCV}'; out = out / MCV if MCV else out; (obj / 'app').mkdir(parents=True, exist_ok=True); out.mkdir(parents=True, exist_ok=True)
S, VOLK, VMA = pathlib.Path('src'), pathlib.Path('third_party/volk/volk.c'), pathlib.Path('src/vma_impl.cpp')
norm = lambda p: pathlib.Path(os.path.normpath(p))

@functools.lru_cache(None)
def direct(path):
    text = path.read_text(encoding='utf-8', errors='replace') if path.exists() else ''
    return [norm(path.parent / m) for m in re.findall(r'^\s*#\s*include\s+"([^"]+)"', text, re.M)]

@functools.lru_cache(None)
def headers(path):
    seen, todo = set(), list(direct(path))
    while todo:
        h = todo.pop()
        if h in seen or not h.exists(): continue
        seen.add(h)
        if h.parts[0] == 'src': todo += direct(h)
    return frozenset(seen)

@functools.lru_cache(None)
def beside(h): return [p for p in [h.with_suffix('.cpp'), *h.parent.glob(h.stem + '_*.cpp')] if p.exists()]

@functools.lru_cache(None)
def needs(c, checking):  # c 가 바로 끌어 쓰는 소스. 이름이 _verify 로 끝나는 것은 검사 프로그램에만 넣는다
    if c == S / 'addons/addons.cpp': more = set(S.glob('addons/*/*.cpp'))  # 애드온은 폴더에 있는 것이 모두 들어간다
    else: more = set()
    for h in headers(c):
        if h.name == 'volk.h': more.add(VOLK)
        elif h.name == 'vk_mem_alloc.h': more.add(VMA)
        elif h.parts[0] == 'src': more.update(p for p in beside(h) if checking or not p.stem.endswith('_verify'))
    return sorted(more)

def units(main):  # 차례가 늘 같아야 바뀌지 않은 프로그램을 다시 잇지 않는다
    seen, todo = {}, [main]
    while todo:
        c = todo.pop()
        if c not in seen: seen[c] = True; todo += needs(c, main.stem.startswith('verify'))
    return list(seen)

objOf = lambda c: (obj / 'app' if c.parent.name == 'app' else obj) / (('_'.join(c.parts[1:-1]) + '_' if 'addons' in c.parts else '') + c.stem + '.obj')
CL = str(VC / 'bin/Hostx64/x64/cl.exe'); RC = str(KIT / 'bin' / V / 'x64/rc.exe')
SLOTS = pathlib.Path(os.environ.get('SLOTS', 'build/.slots')); SLOTS.mkdir(parents=True, exist_ok=True)
@contextlib.contextmanager
def slot(n=4):  # 제작자가 PC 를 쓰는 동안 버벅이지 않을 만큼 (2026-12-28 "cpu 지나치게 많이쓰진마")
     # 여러 작업자가 동시에 빌드해도 PC 전체에서 컴파일러는 n 개까지만. 프로세스가 죽으면 잠금은 저절로 풀린다
    quiet.wait(compiling=True)
    few = min(int(os.environ.get('COMPILES', n)), int(os.environ.get('PLAYING', 2)) if quiet.playing() else 6)
    while True:
        n = 14 if (SLOTS / 'full').exists() and not quiet.playing() else few  # full: 제작자가 전력으로 돌려도 된다고 한 동안 두는 파일. 게임을 켜면 그동안은 둘로 (2026-12-30 "너무 코어 많이쓰는거같은데")
        if any((SLOTS / p).exists() and time.time() - (SLOTS / p).stat().st_mtime < s for p, s in (('pause', 900), (f'pause_{os.environ.get("BOX", "")}', 7200))): time.sleep(1); continue  # 시험이 도는 중이거나, 더 급한 일에 이 일이 비켜 주는 중
        for i in range(n):
            f = open(SLOTS / str(i), 'a+')
            try: f.seek(0); msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
            except OSError: f.close(); continue
            try: yield
            finally: f.seek(0); msvcrt.locking(f.fileno(), msvcrt.LK_UNLCK, 1); f.close()
            return
        time.sleep(0.2)
def run(args):  # 출력을 파이프로 받지 않는다: cl 이 띄우는 vctip.exe 가 그 파이프를 물려받아 몇 분씩 쥐고 있기도 하다
    with slot(), tempfile.TemporaryFile() as f:
        r = subprocess.run([CL, *args], env=env, stdin=subprocess.DEVNULL, stdout=f, stderr=subprocess.STDOUT, creationflags=0x40); f.seek(0)  # 가장 낮은 우선순위
        r.stdout, r.stderr = f.read().decode('utf-8', 'replace'), ''; return r

changed = functools.lru_cache(None)(lambda p: p.stat().st_mtime)
def compile(c):
    o = objOf(c); newest = max(map(changed, [c, *headers(c)]))
    if o.exists() and o.stat().st_mtime > newest: return True
    r = run([*FLAGS, '/c', str(c), f'/Fo{o}.tmp']); text = [re.sub(r'^.*\\src\\', 'src/', l) for l in (r.stdout + r.stderr).splitlines()]
    if r.returncode:
        o.unlink(missing_ok=True); print(f'== 실패: {c.as_posix()}', *[l for l in text if 'error' in l][:12], sep='\n'); return False
    os.replace(f'{o}.tmp', o)  # 도중에 끊겨도 깨진 파일이 남지 않게
    for l in [l for l in text if 'warning' in l][:6]: print(l)
    return True

names = sys.argv[1:] or [p.stem for p in sorted((S / 'app').glob('*.cpp'))]; plan = {}
for n in names:
    if (S / 'app' / f'{n}.cpp').exists(): plan[n] = units(S / 'app' / f'{n}.cpp')
    else: print('없는 프로그램:', n)
with concurrent.futures.ThreadPoolExecutor(14) as pool:
    todo = list(dict.fromkeys(c for u in plan.values() for c in u)); ok = dict(zip(todo, pool.map(compile, todo)))
def link(n):
    u = plan[n]
    if not all(ok[c] for c in u): print('== 링크 안 함:', n); return False
    exe = out / f'{n}.exe'; objs = [objOf(c) for c in u]; rc = S / 'app' / f'{n}.rc'
    if rc.exists():  # 아이콘, 이름, manifest
        res = obj / 'app' / f'{n}.res'
        if not res.exists() or res.stat().st_mtime < max(p.stat().st_mtime for p in rc.parent.glob(f'{n}.*')):
            r = subprocess.run([RC, '/nologo', '/fo', str(res), str(rc)], env=env, capture_output=True, encoding='utf-8', errors='replace')
            if r.returncode: print('== 실패:', rc.as_posix(), r.stdout, r.stderr); return False
        objs.append(res)
    used = obj / 'app' / f'{n}.list'; parts = '\n'.join(map(str, objs))  # 파일을 지웠을 때도 다시 잇게
    if exe.exists() and exe.stat().st_mtime > max(o.stat().st_mtime for o in objs) and used.exists() and used.read_text(encoding='utf-8') == parts: print('그대로:', exe.as_posix()); return True
    r = run(['/nologo', '/MT', *map(str, objs), f'/Fe{exe}', '/link', *(['/SUBSYSTEM:WINDOWS', '/ENTRY:wmainCRTStartup'] if n == 'client' else []), *(['/MANIFEST:NO'] if rc.exists() else []), 'dev/natives/SDL3.lib', 'delayimp.lib', '/DELAYLOAD:SDL3.dll', '/IGNORE:4199', *([f'/MAP:{exe}.map'] if n == 'client' else [])])  # 주소 지도는 죽은 자리를 찾을 본체에만
    if r.returncode: print(f'== 링크 실패: {n}', *[l for l in r.stdout.splitlines() if 'error' in l][:8], sep='\n'); return False
    used.write_text(parts, encoding='utf-8'); print('빌드됨:', exe.as_posix()); return True
with concurrent.futures.ThreadPoolExecutor(14) as pool: linked = list(pool.map(link, plan))
sys.exit(len(plan) != len(names) or not all(linked))
