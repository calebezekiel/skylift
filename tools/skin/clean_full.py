import cv2, numpy as np
a = cv2.imread('full.png').astype(np.float32)
H, W = a.shape[:2]
yy, xx = np.mgrid[0:H, 0:W]

def rowfill(x0, y0, x1, y1, pct=25):
    reg = a[y0:y1, x0:x1]
    lum = reg.mean(axis=2)
    for r in range(reg.shape[0]):
        thr = np.percentile(lum[r], pct)
        sel = reg[r][lum[r] <= thr + 2]
        reg[r, :] = sel.mean(axis=0)
    # soften horizontal seams
    a[y0:y1, x0:x1] = cv2.GaussianBlur(reg, (1, 9), 0)

def gradfill(x0, y0, x1, y1):
    top = np.median(a[y0:y0 + 6, x0 + 20:x1 - 20].reshape(-1, 3), axis=0)
    bot = np.array([40, 14, 6], np.float32)  # deep navy (BGR)
    t = np.linspace(0, 1, y1 - y0)[:, None, None]
    a[y0:y1, x0:x1] = top * (1 - t) + bot * t

def radialfill(cx, cy, r0, r1, rs, keep=None):
    d = np.hypot(xx - cx, yy - cy)
    m = (d >= r0) & (d <= r1)
    if keep is not None:
        for (kx0, ky0, kx1, ky1) in keep:
            m &= ~((xx >= kx0) & (xx <= kx1) & (yy >= ky0) & (yy <= ky1))
    th = np.arctan2(yy[m] - cy, xx[m] - cx)
    # sample ring at rs, averaged over a few radii, per angle (720 bins)
    nb = 1440
    angs = np.linspace(-np.pi, np.pi, nb, endpoint=False)
    samp = np.zeros((nb, 3), np.float32)
    for k, t in enumerate(angs):
        acc = []
        for rr in (rs, rs + 4, rs + 8):
            px, py = int(round(cx + rr * np.cos(t))), int(round(cy + rr * np.sin(t)))
            acc.append(a[py, px])
        samp[k] = np.median(acc, axis=0)
    # smooth around the circle
    samp = np.concatenate([samp[-20:], samp, samp[:20]])
    samp = cv2.GaussianBlur(samp.reshape(-1, 1, 3), (1, 21), 0).reshape(-1, 3)[20:-20]
    idx = ((th + np.pi) / (2 * np.pi) * nb).astype(int) % nb
    a[m] = samp[idx]

def inpaint(mask):
    global a
    img = np.clip(a, 0, 255).astype(np.uint8)
    a = cv2.inpaint(img, mask.astype(np.uint8) * 255, 9, cv2.INPAINT_TELEA).astype(np.float32)

# --- clean knob cap sprite from knob 1 (pointer at about 59 degrees) ---
cx, cy, R = 332, 495, 108
src = a.copy()
cap = src[cy - R:cy + R + 1, cx - R:cx + R + 1].copy()
mir = cap[:, ::-1].copy()
cyy, cxx = np.mgrid[-R:R + 1, -R:R + 1]
ang = np.degrees(np.arctan2(cxx, -cyy))  # from top, clockwise
rad = np.hypot(cxx, cyy)
w = np.clip((17 - np.abs(ang - 43)) / 4, 0, 1) * (rad > 10)
cap = cap * (1 - w[..., None]) + mir * w[..., None]
vm = cap[::-1, :].copy()
wv = np.clip((cyy - 40) / 18, 0, 1)
cap = cap * (1 - wv[..., None]) + vm * wv[..., None]
alpha = np.clip((103.5 - rad) * 0.9, 0, 1)
capa = np.dstack([np.clip(cap, 0, 255), alpha * 255]).astype(np.uint8)
cv2.imwrite('out/cap.png', capa)

# --- knobs: clear arcs, glow and marker (code draws them) ---
K = [(332, 495), (332, 928), (332, 1348), (2912, 495), (2912, 928), (2912, 1348)]
for (kx, ky) in K:
    pill = (kx - 108, ky + 64, kx + 118, ky + 150)
    radialfill(kx, ky, 98, 172, 178, keep=[pill])
    px0 = kx - 102 if kx < 2000 else kx - 100
    rowfill(px0 + 18, ky + 76, px0 + 197, ky + 137)          # value pill text

# --- dropdown texts (keep the painted arrow) ---
for (kx, ky) in K:
    x0, x1 = (630, 1090) if kx < 2000 else (3212, 3678)
    rowfill(x0 + 22, ky - 32, x1 - 82, ky + 31)
for (x0, x1) in [(552, 1080), (1535, 1893), (2333, 2735), (3157, 3521)]:
    rowfill(x0 + 22, 1631, x1 - 82, 1691)

# --- spectrums and status text ---
gradfill(200, 42, 833, 160)
gradfill(2578, 42, 3152, 160)
gradfill(85, 1742, 3755, 1884)
rowfill(945, 46, 1262, 146, 20)

# --- build ring: track, value pill, pointer ---
bx, by = 1932, 1123
radialfill(bx, by, 284, 352, 362, keep=[(1745, 1318, 2095, 1420)])
rowfill(1772, 1335, 2068, 1405)
m = (xx > 1898) & (xx < 1950) & (yy > 852) & (yy < 962)
inpaint(m)

cv2.imwrite('out/full_clean.png', np.clip(a, 0, 255).astype(np.uint8))
cv2.imwrite('out/full_clean_small.jpg', cv2.resize(np.clip(a, 0, 255).astype(np.uint8), (1920, 960), interpolation=cv2.INTER_AREA))
