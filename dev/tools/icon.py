# exe 의 아이콘: 파란 블록에 E (우리 것. 모장의 그림이 아니다). python dev/tools/icon.py -> src/app/client.ico
from PIL import Image
N = 16; import random; random.seed(7)
def face(base, marks=()):  # 16x16 도트 한 면
    im = Image.new('RGBA', (N, N))
    for y in range(N):
        for x in range(N):
            k = 1 + random.uniform(-.09, .09) - (.25 if x in (0, N - 1) or y in (0, N - 1) else 0)
            im.putpixel((x, y), tuple(min(255, int(c * k)) for c in base) + (255,))
    for x, y in marks: im.putpixel((x, y), (255, 255, 255, 255))
    return im
LETTER = ['######', '##....', '##....', '#####.', '##....', '##....', '######']
word = [(5 + x, 4 + y) for y, row in enumerate(LETTER) for x, c in enumerate(row) if c == '#']
top, left, right = face((96, 178, 238)), face((36, 116, 190), word), face((22, 82, 146))
S = 256; out = Image.new('RGBA', (S, S)); W, H = 112, 56  # 등각: 윗면 마름모의 반너비, 반높이
cx, cy, E = S / 2, 14, 2 * H + 8
for py in range(S):
    for px in range(S):
        x, y = px + .5 - cx, py + .5 - cy
        u, v = (x / W + y / H) / 2, (y / H - x / W) / 2
        if 0 <= u < 1 and 0 <= v < 1: out.putpixel((px, py), top.getpixel((int(u * N), int(v * N)))); continue
        s = x / W; d = (y - H - (H - abs(x) / W * H)) / E
        if 0 <= d < 1 and -1 <= s < 0: out.putpixel((px, py), left.getpixel((int((s + 1) * N), int(d * N))))
        elif 0 <= d < 1 and 0 <= s < 1: out.putpixel((px, py), right.getpixel((int(s * N), int(d * N))))
out.save('src/app/client.ico', sizes=[(s, s) for s in (16, 24, 32, 48, 64, 128, 256)]); out.save('build/icon.png')
