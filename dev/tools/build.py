# build.sh 의 몸통. 프로그램이 실제로 끌어 쓰는 소스만, 바뀐 것만 다시 컴파일한다.
# /MT: 다른 PC 에 VC++ 런타임이 없어도 exe 하나로 켜지게.
# /DNDEBUG: 라이브러리의 assert 는 이 PC 의 폴더 이름을 exe 에 적어 넣는다. 끈다
# 규칙: 소스가 포함한 헤더 X.h 옆에 X.cpp(와 X_*.cpp)가 있으면 그것도 함께 컴파일해 링크한다.
import concurrent.futures, contextlib, functools, msvcrt, os, pathlib, re, subprocess, sys, tempfile, time
root = pathlib.Path(__file__).resolve().parents[2]; os.chdir(root)
from msvc import KIT, V, VC, env
try: import quiet
except ImportError: quiet = type('', (), {'wait': staticmethod(lambda: None), 'playing': staticmethod(lambda: False)})  # 공개 저장소에는 없다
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

def units(main):  # 이름이 _verify 로 끝나는 것은 검사 프로그램에만 넣는다
    seen, todo = [], [main]; checking = main.stem.startswith('verify')
    while todo:
        c = todo.pop()
        if c in seen: continue
        seen.append(c)
        if c == S / 'addons/addons.cpp': todo += sorted(S.glob('addons/*/*.cpp'))  # 애드온은 폴더에 있는 것이 모두 들어간다
        for h in headers(c):
            if h.name == 'volk.h': todo.append(VOLK)
            elif h.name == 'vk_mem_alloc.h': todo.append(VMA)
            elif h.parts[0] == 'src': todo += [p for p in [h.with_suffix('.cpp'), *h.parent.glob(h.stem + '_*.cpp')] if p.exists() and (checking or not p.stem.endswith('_verify'))]
    return seen

objOf = lambda c: (obj / 'app' if c.parent.name == 'app' else obj) / (('_'.join(c.parts[1:-1]) + '_' if 'addons' in c.parts else '') + c.stem + '.obj')
CL = str(VC / 'bin/Hostx64/x64/cl.exe'); RC = str(KIT / 'bin' / V / 'x64/rc.exe')
SLOTS = pathlib.Path(os.environ.get('SLOTS', 'build/.slots')); SLOTS.mkdir(parents=True, exist_ok=True)
@contextlib.contextmanager
def slot(n=4):  # 제작자가 PC 를 쓰는 동안 버벅이지 않을 만큼 (2026-12-28 "cpu 지나치게 많이쓰진마")
     # 여러 작업자가 동시에 빌드해도 PC 전체에서 컴파일러는 n 개까지만. 프로세스가 죽으면 잠금은 저절로 풀린다
    quiet.wait()
    n = min(int(os.environ.get('COMPILES', n)), 6)  # 다른 시험이 돌지 않을 때만 6 까지
    if os.environ.get('WITH_GAME') and quiet.playing(): n = 2
    while True:
        if (SLOTS / 'pause').exists() and time.time() - (SLOTS / 'pause').stat().st_mtime < 900: time.sleep(1); continue  # bench.py 가 프레임을 재는 중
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

def compile(c):
    o = objOf(c); newest = max(p.stat().st_mtime for p in [c, *headers(c)])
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
with concurrent.futures.ThreadPoolExecutor(8) as pool:
    todo = list(dict.fromkeys(c for u in plan.values() for c in u)); ok = dict(zip(todo, pool.map(compile, todo)))
bad = len(plan) != len(names)
for n, u in plan.items():
    if not all(ok[c] for c in u): bad = True; print('== 링크 안 함:', n); continue
    exe = out / f'{n}.exe'; objs = [objOf(c) for c in u]; rc = S / 'app' / f'{n}.rc'
    if rc.exists():  # 아이콘, 이름, manifest
        res = obj / 'app' / f'{n}.res'
        if not res.exists() or res.stat().st_mtime < max(p.stat().st_mtime for p in rc.parent.glob(f'{n}.*')):
            r = subprocess.run([RC, '/nologo', '/fo', str(res), str(rc)], env=env, capture_output=True, encoding='utf-8', errors='replace')
            if r.returncode: bad = True; print('== 실패:', rc.as_posix(), r.stdout, r.stderr); continue
        objs.append(res)
    used = obj / 'app' / f'{n}.list'; parts = '\n'.join(map(str, objs))  # 파일을 지웠을 때도 다시 잇게
    if exe.exists() and exe.stat().st_mtime > max(o.stat().st_mtime for o in objs) and used.exists() and used.read_text(encoding='utf-8') == parts: print('그대로:', exe.as_posix()); continue
    r = run(['/nologo', '/MT', *map(str, objs), f'/Fe{exe}', '/link', *(['/SUBSYSTEM:WINDOWS', '/ENTRY:wmainCRTStartup'] if n == 'client' else []), *(['/MANIFEST:NO'] if rc.exists() else []), 'dev/natives/SDL3.lib', 'delayimp.lib', '/DELAYLOAD:SDL3.dll', '/IGNORE:4199', f'/MAP:{exe}.map'])
    if r.returncode: bad = True; print(f'== 링크 실패: {n}', *[l for l in r.stdout.splitlines() if 'error' in l][:8], sep='\n')
    else: used.write_text(parts, encoding='utf-8'); print('빌드됨:', exe.as_posix())
sys.exit(bad)
