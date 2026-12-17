from PIL import Image

W, H = 320, 200
OUT_W, OUT_H = 640, 480
Y_OFF = 40  # 上下各留 40 行黑邊

# 1. 讀取 8-bit 索引檔 (64,000 bytes) 與 8-bit RGB 調色盤 (768 bytes)
idx_data = open("build/l1/frame_5.idx", "rb").read()
pal_data = open("build/l1/frame_5.pal", "rb").read()
assert len(idx_data) == W * H, f"idx 大小錯誤: {len(idx_data)}"
assert len(pal_data) == 256 * 3, f"pal 大小錯誤: {len(pal_data)}"

# 2. 查表還原 320x200 原始彩圖
img_320 = Image.new("RGB", (W, H))
px = img_320.load()
for y in range(H):
    for x in range(W):
        idx = idx_data[y * W + x]
        r = pal_data[idx * 3 + 0]
        g = pal_data[idx * 3 + 1]
        b = pal_data[idx * 3 + 2]
        px[x, y] = (r, g, b)
img_320.save("build/l1/restored_320x200.png")

# 3. 照板子格式放大 2x2 並加黑邊，輸出 640x480 方便跟 title.png 對照
img_640 = Image.new("RGB", (OUT_W, OUT_H), (0, 0, 0))
img_640.paste(img_320.resize((W * 2, H * 2), Image.NEAREST), (0, Y_OFF))
img_640.save("build/l1/restored_640x480.png")

# 4. 與 title.png 比對平均每通道色差（確認 R/G/B 順序沒有相反）
ref = Image.open("build/l1/title.png").convert("RGB")
assert ref.size == (OUT_W, OUT_H)
diff_rgb = 0
diff_bgr = 0
for y in range(0, OUT_H, 4):
    for x in range(0, OUT_W, 4):
        rr, rg, rb = img_640.getpixel((x, y))
        tr, tg, tb = ref.getpixel((x, y))
        diff_rgb += abs(rr - tr) + abs(rg - tg) + abs(rb - tb)
        diff_bgr += abs(rb - tr) + abs(rg - tg) + abs(rr - tb)
n = (OUT_W // 4) * (OUT_H // 4) * 3
print("已輸出 build/l1/restored_320x200.png 與 build/l1/restored_640x480.png")
print(f"平均每通道色差 -> RGB 順序: {diff_rgb / n:.2f} / BGR 順序: {diff_bgr / n:.2f}")
