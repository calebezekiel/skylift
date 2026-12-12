import cv2, numpy as np, skinlib as L
L.load('compact.png')
# knobs: clear the blue rings (code draws them); caps are covered by the cap sprite in code
for kx in (1930, 2147, 2366, 2585, 2803, 3022):
    L.radialfill(kx, 370, 70, 104, 110)
# build: thin ring, pointer, value text
L.radialfill(1351, 354, 164, 194, 200, keep=[(1250, 490, 1450, 562)])
m = (L.xx > 1336) & (L.xx < 1366) & (L.yy > 200) & (L.yy < 252)
L.inpaint(m)
L.rowfill(1275, 505, 1425, 548)
# texts
L.rowfill(808, 292, 1080, 350)                      # preset
for x0, x1 in ((3170, 3330), (3348, 3515), (3535, 3697)):
    L.rowfill(x0 + 14, 324, x1 - 48, 375)
L.rowfill(290, 462, 535, 505, 20)                   # status
img = np.clip(L.a, 0, 255).astype(np.uint8)[88:588]
cv2.imwrite('out/compact_clean.png', img)
cv2.imwrite('v4.png', img[:, ::2])
