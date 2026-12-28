# 나눠 줄 exe 하나를 만든다: client.exe 뒤에 표(data)와 DLL 을 묶어 붙인다. 켜면 옆에 .minecraft 를 만들고 풀어 쓴다 (src/install.cpp)
#   python -X utf8 dev/tools/dist.py [client.exe] [나올 자리]      기본: build/main/client.exe -> build/dist/Equilient.exe
# 모장의 파일은 넣지 않는다. 처음 켤 때 모장에서 받는다 (주소와 검사값은 version.tsv)
import hashlib, io, os, pathlib, shutil, sys, zipfile
root = pathlib.Path(__file__).resolve().parents[2]; os.chdir(root)
src, out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else 'build/main/client.exe'), pathlib.Path(sys.argv[2] if len(sys.argv) > 2 else 'build/dist/Equilient.exe')
files = {f'data/{f.name}': f.read_bytes() for f in sorted(pathlib.Path('data').iterdir()) if f.is_file()}
files.update({f'data/icon_{f.name}': f.read_bytes() for f in sorted(pathlib.Path('src/icons').glob('*.png'))})  # 인스턴스 아이콘
files.update({n: pathlib.Path('dev/natives', n).read_bytes() for n in ('SDL3.dll', 'shaderc.dll', 'freetype.dll', 'OpenAL.dll', 'WebView2Loader.dll')})
files['version.tsv'] = pathlib.Path('dev/version.tsv').read_bytes()  # jar, 에셋 목록: 검사값, 크기, 주소 (모장의 26.3.json 에서)
client = pathlib.Path('dev/client_id.txt')  # 마이크로소프트에 등록한 앱 번호. 비밀이 아니다
if client.exists(): files['client_id.txt'] = client.read_bytes()
digest = hashlib.sha1()
for name, data in files.items(): digest.update(name.encode() + b'\0' + hashlib.sha1(data).digest())
files['bundle.txt'] = digest.hexdigest()[:12].encode()  # .minecraft/bin 아래 폴더 이름
me = os.environ.get('USERNAME', ''); body = src.read_bytes()
if me and (me.encode() in body or me.encode('utf-16-le') in body): sys.exit(f'{src} 안에 이 PC 의 사용자 이름이 들어 있어 만들지 않음')  # 빌드 경로가 새는 것을 막는다
out.parent.mkdir(parents=True, exist_ok=True); part = out.with_suffix('.part'); shutil.copyfile(src, part)
with zipfile.ZipFile(part, 'a', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for name, data in files.items(): z.writestr(zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0)), data, zipfile.ZIP_DEFLATED, 9)
os.replace(part, out)
print(out.as_posix(), f'{out.stat().st_size / 1e6:.1f} MB, 묶음 {files["bundle.txt"].decode()}, 파일 {len(files)}개', '' if client.exists() else '· 로그인 앱 번호 없음 (dev/client_id.txt)')
