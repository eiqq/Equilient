# 나눠 줄 exe 하나를 만든다: 맨 앞 버전의 본체(런처를 겸한다) 뒤에 모든 버전의 표와 나머지 본체, DLL 을 묶어 붙인다. 켜면 옆에 풀어 쓴다 (src/install.cpp)
#   python -X utf8 dev/tools/dist.py                                       버전마다 빌드해서 build/dist/Equilient.exe 로
#   python -X utf8 dev/tools/dist.py <맨 앞 버전의 client.exe> [나올 자리]      이미 빌드해 둔 것(build/main*)으로
# 모장의 파일은 넣지 않는다. 처음 켤 때 모장에서 받는다 (주소와 검사값은 version.tsv)
import hashlib, os, pathlib, re, shutil, subprocess, sys, zipfile
root = pathlib.Path(__file__).resolve().parents[2]; os.chdir(root); S = pathlib.Path(os.environ.get('SRC', 'src'))
versions = re.findall(r'"([\d.]+)"', re.search(r'kVersions\[\]\{(.*?)\}', (S / 'version.h').read_text(encoding='utf-8'))[1])  # 새것부터
here = lambda v: pathlib.Path('.' if v == '26.3' else f'versions/{v}'); body = lambda v: pathlib.Path('build/main' if v == '26.3' else f'build/main-{v}', 'client.exe')
if len(sys.argv) < 2:
    body = lambda v: pathlib.Path('build', v, 'client.exe')
    for v in versions: subprocess.run([sys.executable, 'dev/tools/build.py', 'client'], check=True, env=dict(os.environ, MCV=v))
src, out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else body(versions[0])), pathlib.Path(sys.argv[2] if len(sys.argv) > 2 else 'build/dist/Equilient.exe'); files = {}
for v in versions:
    files.update({f'data/{v}/{f.name}': f.read_bytes() for f in sorted((here(v) / 'data').iterdir()) if f.is_file()})
    files[f'data/{v}/version.tsv'] = (here(v) / 'dev/version.tsv').read_bytes()  # jar, 에셋 목록: 검사값, 크기, 주소 (모장의 <버전>.json 에서)
    if v != versions[0]: files[f'data/{v}/Equilient.exe'] = body(v).read_bytes()
files.update({f'data/{versions[0]}/icon_{f.name}': f.read_bytes() for f in sorted((S / 'icons').glob('*.png'))})  # 인스턴스 아이콘. 런처만 쓴다
files.update({n: pathlib.Path('dev/natives', n).read_bytes() for n in ('SDL3.dll', 'shaderc.dll', 'freetype.dll', 'OpenAL.dll', 'WebView2Loader.dll')})
client = pathlib.Path('dev/client_id.txt')  # 마이크로소프트에 등록한 앱 번호. 비밀이 아니다
if client.exists(): files['client_id.txt'] = client.read_bytes()
digest = hashlib.sha1()
for name, data in files.items(): digest.update(name.encode() + b'\0' + hashlib.sha1(data).digest())
files['bundle.txt'] = digest.hexdigest()[:12].encode()  # bin 아래 폴더 이름
me = os.environ.get('USERNAME', '')
for name, data in [(str(src), src.read_bytes()), *((n, d) for n, d in files.items() if n.endswith('.exe'))]:
    if me and (me.encode() in data or me.encode('utf-16-le') in data): sys.exit(f'{name} 안에 이 PC 의 사용자 이름이 들어 있어 만들지 않음')  # 빌드 경로가 새는 것을 막는다
out.parent.mkdir(parents=True, exist_ok=True); part = out.with_suffix('.part'); shutil.copyfile(src, part)
with zipfile.ZipFile(part, 'a', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for name, data in files.items(): z.writestr(zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0)), data, zipfile.ZIP_DEFLATED, 9)
os.replace(part, out)
print(out.as_posix(), f'{out.stat().st_size / 1e6:.1f} MB, 묶음 {files["bundle.txt"].decode()}, 파일 {len(files)}개, 버전 {" ".join(versions)}', '' if client.exists() else '· 로그인 앱 번호 없음 (dev/client_id.txt)')
