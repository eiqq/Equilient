# exe 의 아이콘. python dev/tools/icon.py -> src/app/client.ico, build/icon.png (README 의 그림)
#   큰 크기: 홈 두 줄을 판 정육면체. 왼쪽 면은 E, 오른쪽 면은 ≡ (똑같다는 기호). 작은 크기: 같은 색 바탕에 흰 E, 픽셀에 맞춰 그린다
import math, sys
from PIL import Image, ImageDraw
def cube(size, slot, top='#9DFFE4', left='#22CDBE', right='#4A5CF5', inner='#0F7F93', spine=.62):  # 홈의 두께는 크기마다 다르게: 작을수록 굵어야 보인다
    K = 8; n = size * K; im = Image.new('RGBA', (n, n)); d = ImageDraw.Draw(im); s = .2465; c = math.cos(math.radians(30))
    def face(color, *points): d.polygon([(n * (.5 + (x - y) * c * s), n * (.5 + (x + y) * .5 * s - z * s)) for x, y, z in points], fill=color)
    t = (2 - 2 * slot) / 3; floors = [-1, -1 + t + slot, -1 + 2 * (t + slot)]
    for a in floors:  # 아래 판부터
        b = a + t; face(top if a == floors[-1] else inner, (-1, -1, b), (1, -1, b), (1, 1, b), (-1, 1, b)); face(right, (1, -1, a), (1, 1, a), (1, 1, b), (1, -1, b)); face(left, (-1, 1, a), (1, 1, a), (1, 1, b), (-1, 1, b))
    face(left, (-1, 1, -1), (-1 + spine, 1, -1), (-1 + spine, 1, 1), (-1, 1, 1)); return im.resize((size, size), Image.LANCZOS)
def tile(size, spine, bars, radius, a=(25, 205, 190), b=(74, 63, 232)):  # spine, bars: 픽셀로 잰 네모 (x, y, 너비, 높이)
    K = 8; n = size * K; mask = Image.new('L', (n, n)); ImageDraw.Draw(mask).rounded_rectangle([0, 0, n - 1, n - 1], radius * K, fill=255); im = Image.new('RGBA', (size, size)); d = ImageDraw.Draw(im)
    for y in range(size): d.line([(0, y), (size, y)], fill=tuple(round(p + (q - p) * y / (size - 1)) for p, q in zip(a, b)) + (255,))
    for x, y, w, h in (spine, *bars): d.rectangle([x, y, x + w - 1, y + h - 1], fill=(255, 255, 255, 255))
    im.putalpha(mask.resize((size, size), Image.LANCZOS)); return im
def icons():
    small = {16: tile(16, (4, 4, 2, 8), [(7, 4, 5, 2), (7, 7, 5, 2), (7, 10, 5, 2)], 3.5), 20: tile(20, (5, 5, 3, 10), [(9, 5, 6, 2), (9, 9, 6, 2), (9, 13, 6, 2)], 4.5), 24: tile(24, (6, 6, 3, 12), [(10, 6, 8, 3), (10, 10.5, 8, 3), (10, 15, 8, 3)], 5)}
    small[24] = tile(24, (6, 6, 3, 13), [(10, 6, 8, 3), (10, 11, 8, 3), (10, 16, 8, 3)], 5)
    return {**small, **{s: cube(s, slot) for s, slot in ((32, .44), (40, .42), (48, .4), (64, .38), (96, .36), (128, .35), (256, .34))}}
if __name__ == '__main__':
    all = icons(); all[256].save('src/app/client.ico', format='ICO', sizes=[(s, s) for s in all], append_images=[all[s] for s in all if s != 256]); cube(512, .34).save('build/icon.png')
