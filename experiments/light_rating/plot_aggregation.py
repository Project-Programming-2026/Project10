"""対戦相手ごとの集計の実験（aggregation.sh）のグラフ（SVG）と表の値を作る。Python標準ライブラリだけを使う。
使い方：python3 plot_aggregation.py [作業先の名前（既定 aggregation）] [出力先の名前（既定 figures）]
入力は runs/comparisons/light_rating/作業先/results/ の short.csv・long_curves.csv、出力は同じ場所の出力先/。
figures/ が既にあれば上書きせずに止まる。表の値（平均MSE・相対差・改善した試行の数・時間）は標準出力に出す。
- 差は、同じ試行どうしの相対差の平均（%）。
- 時間は、評価時点ごとの推定の秒（試合の追加と更新）の、5試行の中央値。
- 色は既定パレットの検証済みの順（青・橙・水色・黄）を手法に固定し、線の種類でも区別する。
  白地とのコントラストが3:1未満の色があるため、すべての棒・線に名前か値のラベルを付ける。
"""
import csv
import math
import statistics as st
import sys
from collections import defaultdict
from html import escape
from pathlib import Path

BLUE, ORANGE, AQUA, YELLOW = "#257de0", "#f47230", "#00b894", "#f2a600"
TEXT, TEXT2, GRID, AXIS = "#191919", "#666666", "#e5e5e5", "#999999"
FONT = "Hiragino Sans, 'Hiragino Kaku Gothic ProN', 'Noto Sans CJK JP', 'Yu Gothic', sans-serif"

root = Path(__file__).resolve().parents[2] / "runs" / "comparisons" / "light_rating" / (
    sys.argv[1] if len(sys.argv) > 1 else "aggregation")
out = root / (sys.argv[2] if len(sys.argv) > 2 else "figures")
if out.exists():
    sys.exit(f"既に存在するため上書きしません: {out}")


def read(name):
    return list(csv.DictReader(open(root / "results" / name, encoding="utf-8")))


class Svg:
    def __init__(self, width, height, title, subtitle):
        self.w, self.h = width, height
        self.parts = [f'<rect width="{width}" height="{height}" fill="#ffffff"/>']
        self.text(24, 34, title, size=18, weight="bold")
        self.text(24, 56, subtitle, size=13, color=TEXT2)

    def text(self, x, y, s, size=13, color=TEXT, anchor="start", weight="normal"):
        self.parts.append(f'<text x="{x:.1f}" y="{y:.1f}" font-size="{size}" fill="{color}" '
                          f'text-anchor="{anchor}" font-weight="{weight}">{escape(s)}</text>')

    def line(self, x1, y1, x2, y2, color=GRID, width=1, dash=None):
        d = f' stroke-dasharray="{dash}"' if dash else ""
        self.parts.append(f'<line x1="{x1:.1f}" y1="{y1:.1f}" x2="{x2:.1f}" y2="{y2:.1f}" stroke="{color}" '
                          f'stroke-width="{width}"{d}/>')

    def raw(self, s):
        self.parts.append(s)

    def save(self, name, desc):
        head = (f'<svg xmlns="http://www.w3.org/2000/svg" width="{self.w}" height="{self.h}" '
                f'viewBox="0 0 {self.w} {self.h}" font-family="{FONT}" role="img">'
                f'<title>{escape(desc)}</title>')
        out.mkdir(parents=True, exist_ok=True)
        (out / name).write_text(head + "".join(self.parts) + "</svg>\n", encoding="utf-8")


def bar(svg, x0, x1, y, h, color, tip):
    """x0（基準）からx1までの横棒。データ側の端だけ4pxの角丸にする。"""
    left, right = min(x0, x1), max(x0, x1)
    r = min(4, max(right - left, 1) / 2, h / 2)
    if x1 >= x0:
        d = (f"M{left:.1f},{y:.1f} H{right - r:.1f} Q{right:.1f},{y:.1f} {right:.1f},{y + r:.1f} "
             f"V{y + h - r:.1f} Q{right:.1f},{y + h:.1f} {right - r:.1f},{y + h:.1f} H{left:.1f} Z")
    else:
        d = (f"M{right:.1f},{y:.1f} H{left + r:.1f} Q{left:.1f},{y:.1f} {left:.1f},{y + r:.1f} "
             f"V{y + h - r:.1f} Q{left:.1f},{y + h:.1f} {left + r:.1f},{y + h:.1f} H{right:.1f} Z")
    svg.raw(f'<g><title>{escape(tip)}</title><path d="{d}" fill="{color}"/></g>')


def legend(svg, x, y, items, right=None):
    """items: (色, 線の種類, 名前)。線の種類がNoneなら四角。rightを超える項目は次の行へ送る。"""
    left = x
    for color, dash, name in items:
        if right is not None and x > left and x + 28 + 13 * len(name) > right:
            x, y = left, y + 22
        if dash is None:
            svg.raw(f'<rect x="{x}" y="{y - 10}" width="14" height="12" rx="2" fill="{color}"/>')
        else:
            d = f' stroke-dasharray="{dash}"' if dash else ""
            svg.raw(f'<line x1="{x}" y1="{y - 4}" x2="{x + 22}" y2="{y - 4}" stroke="{color}" stroke-width="2"{d}/>')
        svg.text(x + (20 if dash is None else 28), y, name, size=12)
        x += 28 + 13 * len(name) + 24


def pct(v, digits=1):
    """符号付きの百分率。負の符号はマイナス記号（−）で書く。"""
    return f"{v:+.{digits}f}%".replace("-", "−")


def relative(rows, base):
    """同じ試行どうしの相対差（%）の平均・標準偏差と、改善した試行の数。rows・baseは試行→値。"""
    diffs = [100 * (rows[t] / base[t] - 1) for t in sorted(base)]
    return st.mean(diffs), st.stdev(diffs), sum(d < 0 for d in diffs), len(diffs)


# ---------- 読み込み ----------
short = defaultdict(dict)  # (生成モデル, 版, 手法, window) → 試行 → 20時点の平均MSE
for r in read("short.csv"):
    short[(r["model"], r["build"], r["method"], int(r["window"]))][int(r["trial"])] = float(r["mse"])
short_seconds = defaultdict(list)
for r in read("short.csv"):
    short_seconds[(r["model"], r["build"], r["method"], int(r["window"]))].append(float(r["seconds"]))
curves = defaultdict(lambda: defaultdict(dict))  # (版, 手法, window) → 各人の試合数 → 試行 → (MSE, 秒)
for r in read("long_curves.csv"):
    curves[(r["build"], r["method"], int(r["window"]))][int(r["matches_per_player"])][int(r["trial"])] = (
        float(r["mse"]), float(r["seconds"]))
CHECKPOINTS = sorted(curves[("current", "Glicko(c=0)", 0)])
FULL, WINDOW = ("current", "LogitMAP", 0), ("current", "LogitMAP", 10)
PER_GAME_FULL, PER_GAME_WINDOW = ("per_game", "LogitMAP", 0), ("per_game", "LogitMAP", 10)
GLICKO0, GLICKO5 = ("current", "Glicko(c=0)", 0), ("current", "Glicko(c=5)", 0)


def long_mean(key):
    """試行 → 100時点の平均MSE"""
    trials = curves[key][CHECKPOINTS[0]].keys()
    return {t: st.mean(curves[key][c][t][0] for c in CHECKPOINTS) for t in trials}


def long_last(key):
    return {t: v[0] for t, v in curves[key][CHECKPOINTS[-1]].items()}


# ---------- 表の値（標準出力） ----------
print("## 各人200試合（確認用10試行）：20時点の平均MSE、調整済みGlicko（初期RD 250・rd_growth 5）との差")
for model in ("probit", "logistic"):
    base = short[(model, "current", "Glicko(c=5)", 0)]
    print(f"{model}: Glicko {st.mean(base.values()):.7f}")
    for build, window in (("current", 0), ("per_game", 0), ("current", 10), ("per_game", 10)):
        v = short[(model, build, "LogitMAP", window)]
        m, sd, wins, n = relative(v, base)
        sec = st.mean(short_seconds[(model, build, "LogitMAP", window)])
        print(f"  {build} window={window}: {st.mean(v.values()):.7f} {m:+.2f}% (sd {sd:.2f}, {wins}/{n}) "
              f"推定の合計 {sec:.4f}秒")
    full, per_game = short[(model, "current", "LogitMAP", 0)], short[(model, "per_game", "LogitMAP", 0)]
    print(f"  集計前後のMSEの差の最大：{max(abs(full[t] - per_game[t]) for t in full):.3e}")
print("## 各人1,000試合（5試行）")
for label, f in (("100時点の平均", long_mean), ("1,000試合時点", long_last)):
    for base_key in (GLICKO0, GLICKO5):
        base = f(base_key)
        print(f"{label}: {base_key[1]} {st.mean(base.values()):.7f}")
        for key in (FULL, WINDOW, PER_GAME_FULL):
            v = f(key)
            m, sd, wins, n = relative(v, base)
            print(f"  {key}: {st.mean(v.values()):.7f} {m:+.2f}% (sd {sd:.2f}, min {min(100 * (v[t] / base[t] - 1) for t in v):+.2f}, "
                  f"max {max(100 * (v[t] / base[t] - 1) for t in v):+.2f}, {wins}/{n})")
print("## 評価時点ごとの推定の秒（5試行の中央値）")
TIMED = [(GLICKO0, "Glicko"), (PER_GAME_FULL, "全試合・1試合ずつ"), (FULL, "全試合・相手ごと"),
         (PER_GAME_WINDOW, "直近10時点・1試合ずつ"), (WINDOW, "直近10時点・相手ごと")]


def median_seconds(key, c):
    return st.median(v[1] for v in curves[key][c].values())


for key, name in TIMED:
    total = st.median(sum(curves[key][c][t][1] for c in CHECKPOINTS) for t in curves[key][CHECKPOINTS[0]])
    print(f"{name}: 200試合 {median_seconds(key, 200):.5f}秒、1,000試合 {median_seconds(key, 1000):.5f}秒、"
          f"100時点の合計 {total:.3f}秒")

# ---------- 図1：調整済みのGlickoとの差 ----------
groups = [
    ("各人200試合・プロビット（10試行）", "Glicko：初期RD 250・rd_growth 5",
     lambda key: short[("probit",) + key], short[("probit", "current", "Glicko(c=5)", 0)]),
    ("各人200試合・ロジスティック（10試行）", "Glicko：初期RD 250・rd_growth 5",
     lambda key: short[("logistic",) + key], short[("logistic", "current", "Glicko(c=5)", 0)]),
    ("各人1,000試合・100時点の平均（5試行）", "Glicko：初期RD 250・rd_growth 0",
     long_mean, long_mean(GLICKO0)),
    ("各人1,000試合の時点（5試行）", "Glicko：初期RD 250・rd_growth 0",
     long_last, long_last(GLICKO0)),
]
METHODS = [(FULL, BLUE, "全履歴推定（全試合を見直す）"), (WINDOW, ORANGE, "全履歴推定（直近10時点だけ見直す）")]
values = []
for _, _, get, base in groups:
    values.append([relative(get(key), base) for key, _, _ in METHODS])
low = min(min(m for m, *_ in row) for row in values)
W, X0, X1, TOP, ROW = 900, 330, 860, 110, 74
H = TOP + ROW * len(groups) + 70
svg = Svg(W, H, "調整済みのGlickoに対するMSEの差", "同じ試行どうしの相対差の平均。負の値ほど良い。括弧内は改善した試行の数")
legend(svg, 24, 84, [(c, None, n) for _, c, n in METHODS])
lo = math.floor(low / 5) * 5
scale = lambda v: X1 - (X1 - X0) * v / lo
bottom = TOP + ROW * len(groups)
for v in range(lo, 1, 5):
    svg.line(scale(v), TOP - 6, scale(v), bottom, GRID if v else AXIS)
    svg.text(scale(v), bottom + 18, pct(v, 0) if v else "0", size=12, color=TEXT2, anchor="middle")
svg.text(scale(0) - 8, bottom + 40, "← 良くなる", size=12, color=TEXT2, anchor="end")
for i, ((title, base_name, _, _), row) in enumerate(zip(groups, values)):
    y = TOP + ROW * i
    svg.text(24, y + 16, title, size=13)
    svg.text(24, y + 34, f"基準の{base_name}", size=11, color=TEXT2)
    for j, ((key, color, name), (m, sd, wins, n)) in enumerate(zip(METHODS, row)):
        yy = y + 4 + j * 24
        bar(svg, scale(0), scale(m), yy, 20, color, f"{title}：{name} {pct(m, 2)}（sd {sd:.2f}、{wins}/{n}試行で改善）")
        svg.text(scale(m) - 6, yy + 15, f"{pct(m)}（{wins}/{n}）", size=12, anchor="end")
svg.save("accuracy.svg", "全履歴推定のMSEの、調整済みのGlickoに対する相対差")

# ---------- 図2：長い履歴でのGlickoに対するMSEの比 ----------
W, PX0, PX1, PY0, PY1 = 900, 80, 700, 110, 400
svg = Svg(W, PY1 + 70, "各人1,000試合での、Glickoに対するMSEの比（5試行の平均）",
          "1より小さいほどGlicko（初期RD 250・rd_growth 0）より良い。評価時点は各人10試合ごと")
ratios = {}
for key in (FULL, WINDOW):
    ratios[key] = [st.mean(curves[key][c][t][0] / curves[GLICKO0][c][t][0] for t in curves[key][c]) for c in CHECKPOINTS]
ymin = math.floor(min(min(r) for r in ratios.values()) * 20) / 20
ymax = 1.05
sx = lambda c: PX0 + (PX1 - PX0) * (c - CHECKPOINTS[0]) / (CHECKPOINTS[-1] - CHECKPOINTS[0])
sy = lambda v: PY1 - (PY1 - PY0) * (v - ymin) / (ymax - ymin)
v = ymin
while v <= ymax + 1e-9:
    svg.line(PX0, sy(v), PX1, sy(v), AXIS if abs(v - 1) < 1e-9 else GRID)
    svg.text(PX0 - 8, sy(v) + 4, f"{v:.2f}", size=12, color=TEXT2, anchor="end")
    v += 0.05
svg.text(PX1 + 8, sy(1.0) + 4, "Glicko", size=12, color=TEXT2)
for c in (10, 200, 400, 600, 800, 1000):
    svg.text(sx(c), PY1 + 20, f"{c:,}", size=12, color=TEXT2, anchor="middle")
svg.text((PX0 + PX1) / 2, PY1 + 44, "各人の試合数", size=12, color=TEXT2, anchor="middle")
for key, color, name in [(FULL, BLUE, "全試合"), (WINDOW, ORANGE, "直近10時点")]:
    pts = " ".join(f"{sx(c):.1f},{sy(r):.1f}" for c, r in zip(CHECKPOINTS, ratios[key]))
    dash = "" if key == FULL else ' stroke-dasharray="6 4"'
    svg.raw(f'<polyline points="{pts}" fill="none" stroke="{color}" stroke-width="2"{dash}/>')
    for c, r in zip(CHECKPOINTS, ratios[key]):
        svg.raw(f'<g><title>{escape(name)}：{c}試合 {r:.3f}</title>'
                f'<circle cx="{sx(c):.1f}" cy="{sy(r):.1f}" r="6" fill="transparent"/></g>')
    svg.text(PX1 + 8, sy(ratios[key][-1]) + 4, f"{name} {ratios[key][-1]:.2f}", size=12)
legend(svg, 24, 84, [(BLUE, "", "全履歴推定（全試合を見直す）"), (ORANGE, "6 4", "全履歴推定（直近10時点だけ見直す）")])
svg.save("long.svg", "各人1,000試合での、全履歴推定のMSEのGlickoに対する比")

# ---------- 図3：評価時点ごとの推定の時間 ----------
W, PX0, PX1, PY0, PY1 = 900, 90, 620, 130, 440
svg = Svg(W, PY1 + 70, "評価時点ごとの推定の時間（各人1,000試合、5試行の中央値）",
          "1回の評価時点で、新しい試合を加えて推定し直すまでの秒。縦軸は対数")
LINES = [(GLICKO0, YELLOW, ":", "Glicko"),
         (PER_GAME_FULL, AQUA, "8 4", "全試合・1試合ずつ（変更前）"),
         (FULL, BLUE, "", "全試合・相手ごとに集計"),
         (WINDOW, ORANGE, "2 3", "直近10時点・相手ごとに集計")]
SHORT = {"Glicko": "Glicko", "全試合・1試合ずつ（変更前）": "全試合・変更前", "全試合・相手ごとに集計": "全試合・集計",
         "直近10時点・相手ごとに集計": "直近10時点・集計"}
series = {key: [median_seconds(key, c) for c in CHECKPOINTS] for key, *_ in LINES}
emin = math.floor(math.log10(min(min(s) for s in series.values())))
emax = math.ceil(math.log10(max(max(s) for s in series.values())))
sx = lambda c: PX0 + (PX1 - PX0) * (c - CHECKPOINTS[0]) / (CHECKPOINTS[-1] - CHECKPOINTS[0])
sy = lambda v: PY1 - (PY1 - PY0) * (math.log10(v) - emin) / (emax - emin)
for e in range(emin, emax + 1):
    svg.line(PX0, sy(10 ** e), PX1, sy(10 ** e), GRID)
    svg.text(PX0 - 8, sy(10 ** e) + 4, f"{10 ** e:g}秒", size=12, color=TEXT2, anchor="end")
for c in (10, 200, 400, 600, 800, 1000):
    svg.text(sx(c), PY1 + 20, f"{c:,}", size=12, color=TEXT2, anchor="middle")
svg.text((PX0 + PX1) / 2, PY1 + 44, "各人の試合数", size=12, color=TEXT2, anchor="middle")
ends = []
for key, color, dash, name in LINES:
    pts = " ".join(f"{sx(c):.1f},{sy(s):.1f}" for c, s in zip(CHECKPOINTS, series[key]))
    d = {"": "", ":": ' stroke-dasharray="1 3" stroke-linecap="round"'}.get(dash, f' stroke-dasharray="{dash}"')
    svg.raw(f'<polyline points="{pts}" fill="none" stroke="{color}" stroke-width="2"{d}/>')
    for c, s in zip(CHECKPOINTS, series[key]):
        svg.raw(f'<g><title>{escape(name)}：{c}試合 {s:.5f}秒</title>'
                f'<circle cx="{sx(c):.1f}" cy="{sy(s):.1f}" r="6" fill="transparent"/></g>')
    ends.append([sy(series[key][-1]), f"{SHORT[name]} {series[key][-1]:.4f}秒"])
ends.sort()
for k in range(1, len(ends)):  # 右端のラベルが重ならないよう、16px以上離す
    ends[k][0] = max(ends[k][0], ends[k - 1][0] + 16)
for y, s in ends:
    svg.text(PX1 + 8, y + 4, s, size=12)
legend(svg, 24, 84, [(c, d if d != ":" else "1 3", n) for _, c, d, n in LINES], right=W - 24)
svg.save("time.svg", "評価時点ごとの推定の時間と各人の試合数")
print(f"グラフ：{out}")
