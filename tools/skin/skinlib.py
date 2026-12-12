import cv2, numpy as np
a = None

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


def load(p):
    global a, xx, yy
    a = cv2.imread(p).astype(np.float32)
    yy, xx = np.mgrid[0:a.shape[0], 0:a.shape[1]]
